#include "App.hpp"
#include "MLAdjoint.hpp"
#include "MLLeNet.hpp"
#include "MLDeviceCapabilities.hpp"
#include "Shader.hpp"

#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/InputState.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace MLSec3Demo {

static constexpr uint32_t kGridDim = 128;
static constexpr uint32_t kGridCount = kGridDim * kGridDim; // 16384 points batched on GPU!
static constexpr uint32_t kNumSamples = 256;
static constexpr uint32_t kNumClasses = 2;

static std::string findUiFont() {
    for (const char* p : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "C:/Windows/Fonts/consola.ttf"}) {
        if (std::filesystem::exists(p)) return p;
    }
    return "";
}

enum class DatasetKind : uint32_t {
    TwoSpiral = 0,
    Checkerboard = 1,
    ConcentricRings = 2,
    XOR = 3
};

static const char* datasetName(DatasetKind k) {
    switch (k) {
        case DatasetKind::TwoSpiral:       return "2-Spiral";
        case DatasetKind::Checkerboard:    return "Checkerboard";
        case DatasetKind::ConcentricRings: return "Concentric Rings";
        case DatasetKind::XOR:             return "XOR";
    }
    return "2-Spiral";
}

struct Dataset2D {
    std::vector<float> coords;    // [kNumSamples * 2]
    std::vector<uint32_t> labels; // [kNumSamples]
};

static Dataset2D generateDataset(DatasetKind kind, uint32_t seed = 101u) {
    Dataset2D ds{};
    ds.coords.resize(kNumSamples * 2u);
    ds.labels.resize(kNumSamples);

    std::mt19937 rng(seed);
    std::normal_distribution<float> noise(0.0f, 0.045f);
    std::uniform_real_distribution<float> uni(-0.92f, 0.92f);

    const uint32_t half = kNumSamples / 2u;
    for (uint32_t i = 0; i < kNumSamples; ++i) {
        float x = 0.0f, y = 0.0f;
        uint32_t c = 0u;
        if (kind == DatasetKind::TwoSpiral) {
            c = (i < half) ? 0u : 1u;
            const float t = static_cast<float>(i % half) / static_cast<float>(half);
            const float r = 0.12f + 0.78f * t;
            const float theta = t * 3.14159265f * 2.6f + (c == 1u ? 3.14159265f : 0.0f);
            x = r * std::cos(theta) + noise(rng);
            y = r * std::sin(theta) + noise(rng);
        } else if (kind == DatasetKind::Checkerboard) {
            x = uni(rng);
            y = uni(rng);
            const int gx = static_cast<int>(std::floor((x + 1.0f) * 2.0f));
            const int gy = static_cast<int>(std::floor((y + 1.0f) * 2.0f));
            c = ((gx + gy) & 1) ? 1u : 0u;
        } else if (kind == DatasetKind::ConcentricRings) {
            c = (i < half) ? 0u : 1u;
            const float r = (c == 0u ? 0.34f : 0.76f) + noise(rng) * 1.1f;
            const float ang = (static_cast<float>(i % half) / static_cast<float>(half)) * 6.2831853f;
            x = r * std::cos(ang);
            y = r * std::sin(ang);
        } else { // XOR
            x = uni(rng);
            y = uni(rng);
            if (std::fabs(x) < 0.12f) x += (x >= 0.f ? 0.14f : -0.14f);
            if (std::fabs(y) < 0.12f) y += (y >= 0.f ? 0.14f : -0.14f);
            c = ((x * y) > 0.0f) ? 0u : 1u;
        }
        ds.coords[i * 2u + 0u] = std::clamp(x, -0.98f, 0.98f);
        ds.coords[i * 2u + 1u] = std::clamp(y, -0.98f, 0.98f);
        ds.labels[i] = c;
    }
    return ds;
}

struct SharedState {
    std::mutex mutex;
    float loss{0.0f};
    float accuracy{0.0f};
    uint64_t stepCount{0};
    std::string gradCheckSummary{"Press [G] or button to run GPU Frechet Adjoint Check"};
    std::string deviceLine{};

    std::atomic<uint32_t> datasetIdx{0};
    std::atomic<uint32_t> speedIdx{1};     // 0=Slow(15/s), 1=Medium(60/s), 2=Fast(240/s), 3=Turbo(Max)
    std::atomic<uint32_t> optimizerIdx{0}; // 0=AdamW, 1=SGD
    std::atomic<uint32_t> precisionIdx{0}; // 0=FP32 Tiled, 1=CoopMat FP16->FP32
    std::atomic<bool> playing{false};      // Start PAUSED so user sees Step 0 before training!
    std::atomic<uint32_t> pendingManualSteps{0};
    std::atomic<bool> resetRequested{false};
    std::atomic<bool> rebuildRequested{false};
    std::atomic<bool> gradCheckRequested{false};
    std::atomic<flecs::entity_t> previewTexEntity{0};
    std::atomic<bool> smokeMode{false};
};

// GPU state owned on the Active Render Thread
struct PlaygroundGpuState {
    struct VisPC {
        uint64_t logitsAddr;
        uint64_t ptsAddr;
        uint64_t labelsAddr;
        uint32_t width;
        uint32_t height;
        uint32_t numClasses;
        uint32_t numPts;
    };

    bool initialized{false};
    bool textureRegistered{false};
    uint32_t activeDataset{0};
    uint32_t activePrecision{0};
    uint32_t seedCounter{42u};

    Lu::ML::MLDeviceCapabilities caps{};
    Lu::ML::StagingRing staging{};
    Lu::ML::ReadbackRing readback{};

    // Training model (batch = kNumSamples = 256) and grid-eval inference space (batch = kGridCount = 16384)
    Lu::ML::ComputationalGraphArchitecture fwdArch{};
    std::unique_ptr<Lu::ML::DifferentiableTrainer> trainer{};
    std::shared_ptr<Lu::ML::FunctionSpace> gridSpace{};
    std::unique_ptr<Lu::ML::FunctionPoint> gridPoint{};

    Lu::ML::BufferTensor gridCoordsBuf{};
    Lu::ML::BufferTensor scatterPtsBuf{};
    Lu::ML::BufferTensor scatterLabelsBuf{};
    Lu::ML::ImageTensor boundaryImg{};

    VkDescriptorSetLayout visDsl{VK_NULL_HANDLE};
    VkDescriptorPool visPool{VK_NULL_HANDLE};
    VkDescriptorSet visSet{VK_NULL_HANDLE};
    VkPipelineLayout visLayout{VK_NULL_HANDLE};
    VkPipeline visPipe{VK_NULL_HANDLE};

    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> metricTickets{};
    bool needDatasetUpload{true};
    bool needParamReset{true};
    uint64_t seqCounter{0};
    double stepAccumulator{0.0};
    std::chrono::steady_clock::time_point lastFrameTime{std::chrono::steady_clock::now()};

    void buildModel(uint32_t precisionIdx) {
        activePrecision = precisionIdx;
        const auto prec = (precisionIdx == 1u)
            ? Lu::ML::GemmPrecision::CoopMatFP16ToFP32
            : Lu::ML::GemmPrecision::FP32Tiled;

        fwdArch = Lu::ML::MLPBuilder::build(
            "MLP_2D_Playground",
            {2u, 64u, 64u, kNumClasses},
            Lu::ML::ActivationKind::Tanh,
            prec);

        trainer = std::make_unique<Lu::ML::DifferentiableTrainer>(
            fwdArch, Lu::ML::LossKind::SoftmaxCrossEntropy, kNumSamples,
            Lu::ML::InitKind::XavierUniform, seedCounter);
        trainer->adamW().config().lr = 0.015f;
        trainer->adamW().config().weightDecay = 1e-4f;
        trainer->sgd().config().lr = 0.15f;
        trainer->sgd().config().momentum = 0.9f;

        gridSpace = Lu::ML::FunctionSpaceFunctor::realize(fwdArch);
        gridPoint = std::make_unique<Lu::ML::FunctionPoint>(gridSpace, kGridCount);
        needParamReset = true;
    }

    void init(SharedState& shared) {
        caps = Lu::ML::QueryDeviceCapabilities();
        staging = Lu::ML::StagingRing(8ull * 1024ull * 1024ull);
        readback = Lu::ML::ReadbackRing(1024ull * 1024ull);

        boundaryImg = Lu::ML::ImageTensor::create2D(
            kGridDim, kGridDim, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);
        gridCoordsBuf = Lu::ML::BufferTensor(
            Lu::ML::TensorShape::contiguous({kGridCount, 2u}), Lu::ML::DType::FP32);
        scatterPtsBuf = Lu::ML::BufferTensor(
            Lu::ML::TensorShape::contiguous({kNumSamples, 2u}), Lu::ML::DType::FP32);
        scatterLabelsBuf = Lu::ML::BufferTensor(
            Lu::ML::TensorShape::contiguous({kNumSamples}), Lu::ML::DType::U32);

        // Build visualizer pipeline (ml_prob_grid_vis.comp.spv)
        VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dslInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dslInfo.bindingCount = 1;
        dslInfo.pBindings = &b;
        LU_CHECK_VULKAN(vkCreateDescriptorSetLayout(Lu::Core::vkDevice, &dslInfo, nullptr, &visDsl), "Sec3", "dsl");

        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
        VkDescriptorPoolCreateInfo pInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pInfo.maxSets = 1;
        pInfo.poolSizeCount = 1;
        pInfo.pPoolSizes = &ps;
        LU_CHECK_VULKAN(vkCreateDescriptorPool(Lu::Core::vkDevice, &pInfo, nullptr, &visPool), "Sec3", "pool");

        VkDescriptorSetAllocateInfo aInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        aInfo.descriptorPool = visPool;
        aInfo.descriptorSetCount = 1;
        aInfo.pSetLayouts = &visDsl;
        LU_CHECK_VULKAN(vkAllocateDescriptorSets(Lu::Core::vkDevice, &aInfo, &visSet), "Sec3", "allocSet");

        VkDescriptorImageInfo imgInfo{VK_NULL_HANDLE, boundaryImg.vkImageView(), VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet = visSet;
        wr.dstBinding = 0;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        wr.pImageInfo = &imgInfo;
        vkUpdateDescriptorSets(Lu::Core::vkDevice, 1, &wr, 0, nullptr);

        VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VisPC)};
        VkPipelineLayoutCreateInfo plInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts = &visDsl;
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges = &pcRange;
        LU_CHECK_VULKAN(vkCreatePipelineLayout(Lu::Core::vkDevice, &plInfo, nullptr, &visLayout), "Sec3", "pl");

        Lu::Core::Shader sh("shader/ml/ml_prob_grid_vis.comp.spv");
        VkShaderModule mod = sh.createShaderModule();
        VkComputePipelineCreateInfo cpInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpInfo.stage.module = mod;
        cpInfo.stage.pName = "main";
        cpInfo.layout = visLayout;
        LU_CHECK_VULKAN(vkCreateComputePipelines(Lu::Core::vkDevice, VK_NULL_HANDLE, 1, &cpInfo, nullptr, &visPipe),
                        "Sec3", "pipe");
        vkDestroyShaderModule(Lu::Core::vkDevice, mod, nullptr);

        // Pre-populate static 128x128 grid coordinates in [-1, 1]^2
        buildModel(shared.precisionIdx.load());

        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.deviceLine =
                "GPU: " + caps.deviceName + " | CoopMat KHR: " +
                (caps.supportsCooperativeMatrixKHR ? "YES (16x16x16 FP16->FP32)" : "NO (FP32 Tiled)");
        }
        initialized = true;
    }

    void runFrechetCheck(SharedState& shared) {
        // Test Tanh + SoftmaxCE and ReLU + MSE via finite-difference Fréchet verifier
        auto checkArchCE = Lu::ML::MLPBuilder::build("CheckCE", {4u, 12u, 3u}, Lu::ML::ActivationKind::Tanh, Lu::ML::GemmPrecision::FP32Tiled);
        auto resCE = Lu::ML::VerifyFrechetAdjoint(checkArchCE, Lu::ML::LossKind::SoftmaxCrossEntropy, 8u, 20u, 5e-3f, 5e-3f, 77u);

        auto checkArchMSE = Lu::ML::MLPBuilder::build("CheckMSE", {4u, 10u, 2u}, Lu::ML::ActivationKind::Sigmoid, Lu::ML::GemmPrecision::FP32Tiled);
        auto resMSE = Lu::ML::VerifyFrechetAdjoint(checkArchMSE, Lu::ML::LossKind::MSE, 8u, 16u, 5e-3f, 5e-3f, 99u);

        const std::string msg = resCE.summary + "\n" + resMSE.summary;
        std::cout << "\n[Frechet Verification]\n" << msg << "\n\n";
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.gradCheckSummary = msg;
        }
    }

    void recordFrame(uint32_t frameIndex, const Lu::Core::Command& cmd,
                     Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty,
                     SharedState& shared) {
        if (!initialized) {
            init(shared);
        }

        // Read back previous completed loss & accuracy
        if (metricTickets[frameIndex].valid()) {
            float metrics[2] = {0.f, 0.f};
            readback.readTyped<float>(metricTickets[frameIndex], metrics, 2);
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.loss = metrics[0];
            shared.accuracy = metrics[1];
            shared.stepCount = trainer->stepCount();
        }

        // Register boundaryImg into TexturePackage zero-copy
        const flecs::entity_t texEnt = shared.previewTexEntity.load(std::memory_order_acquire);
        if (!textureRegistered && texEnt != 0) {
            Lu::Core::TextureParameters tp{};
            tp.minFilter = VK_FILTER_LINEAR;
            tp.magFilter = VK_FILTER_LINEAR;
            tp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            tp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            tp.anisotropyEnable = VK_FALSE;
            textures.registerExternalImageView(
                texEnt, kGridDim, kGridDim, boundaryImg.vkFormat(),
                boundaryImg.vkImage(), boundaryImg.vkImageView(), tp);
            textureRegistered = true;
            markDescriptorsDirty = true;
        }

        // Handle model rebuild (precision switch) or Fréchet check request safely
        if (shared.rebuildRequested.exchange(false)) {
            vkDeviceWaitIdle(Lu::Core::vkDevice);
            buildModel(shared.precisionIdx.load());
            needDatasetUpload = true;
            needParamReset = true;
        }
        if (shared.gradCheckRequested.exchange(false)) {
            vkDeviceWaitIdle(Lu::Core::vkDevice);
            runFrechetCheck(shared);
        }
        if (shared.datasetIdx.load() != activeDataset) {
            activeDataset = shared.datasetIdx.load();
            needDatasetUpload = true;
            needParamReset = true;
        }
        if (shared.resetRequested.exchange(false)) {
            seedCounter += 17u;
            needParamReset = true;
        }

        staging.beginFrame(frameIndex);
        readback.beginFrame(frameIndex);

        if (needDatasetUpload) {
            // Upload 128x128 grid coordinates into gridPoint's input buffer
            std::vector<float> gridCoords(kGridCount * 2u);
            for (uint32_t y = 0; y < kGridDim; ++y) {
                for (uint32_t x = 0; x < kGridDim; ++x) {
                    const uint32_t i = y * kGridDim + x;
                    gridCoords[i * 2u + 0u] = ((static_cast<float>(x) + 0.5f) / static_cast<float>(kGridDim)) * 2.0f - 1.0f;
                    gridCoords[i * 2u + 1u] = ((static_cast<float>(y) + 0.5f) / static_cast<float>(kGridDim)) * 2.0f - 1.0f;
                }
            }
            staging.uploadToBuffer(
                cmd.vkCommandBuffer, frameIndex, gridCoords.data(),
                gridCoords.size() * sizeof(float),
                *gridPoint->bufferTensor(fwdArch.inputIds()[0]));

            // Generate and upload dataset into trainer's input/target buffers + scatter buffers
            const Dataset2D ds = generateDataset(static_cast<DatasetKind>(activeDataset), 101u + activeDataset * 13u);
            staging.uploadToBuffer(
                cmd.vkCommandBuffer, frameIndex, ds.coords.data(),
                ds.coords.size() * sizeof(float),
                *trainer->trainPoint().bufferTensor(trainer->desc().inputId));
            staging.uploadToBuffer(
                cmd.vkCommandBuffer, frameIndex, ds.labels.data(),
                ds.labels.size() * sizeof(uint32_t),
                *trainer->trainPoint().bufferTensor(trainer->desc().targetId));
            staging.uploadToBuffer(
                cmd.vkCommandBuffer, frameIndex, ds.coords.data(),
                ds.coords.size() * sizeof(float), scatterPtsBuf);
            staging.uploadToBuffer(
                cmd.vkCommandBuffer, frameIndex, ds.labels.data(),
                ds.labels.size() * sizeof(uint32_t), scatterLabelsBuf);
            needDatasetUpload = false;
        }

        if (needParamReset) {
            trainer->recordResetParameters(
                cmd.vkCommandBuffer, staging, frameIndex, Lu::ML::InitKind::XavierUniform, seedCounter);
            stepAccumulator = 0.0;
            needParamReset = false;
        }

        trainer->optimizerKind() = (shared.optimizerIdx.load() == 0u)
            ? Lu::ML::DifferentiableTrainer::OptimizerKind::AdamW
            : Lu::ML::DifferentiableTrainer::OptimizerKind::SGD;

        const auto now = std::chrono::steady_clock::now();
        const double dtSec = std::clamp(std::chrono::duration<double>(now - lastFrameTime).count(), 0.0, 0.1);
        lastFrameTime = now;

        uint32_t stepsToRun = shared.pendingManualSteps.exchange(0u);
        if (shared.playing.load()) {
            const uint32_t spd = shared.speedIdx.load();
            if (spd >= 3u) {
                stepsToRun = 4u; // Turbo: full RTX 2060 Super speed
            } else {
                static constexpr double kRates[3] = {15.0, 60.0, 240.0};
                stepAccumulator += dtSec * kRates[spd];
                const uint32_t due = static_cast<uint32_t>(stepAccumulator);
                if (due > 0u) {
                    stepAccumulator -= static_cast<double>(due);
                    stepsToRun += std::min(due, 4u);
                }
            }
        } else {
            stepAccumulator = 0.0;
        }

        if (stepsToRun > 0u) {
            for (uint32_t s = 0; s < stepsToRun; ++s) {
                trainer->recordTrainStep(cmd.vkCommandBuffer, kNumSamples, frameIndex);
            }
        } else {
            trainer->recordForwardAndAdjoint(cmd.vkCommandBuffer, kNumSamples, frameIndex, false);
        }

        // Copy latest trained parameters theta -> gridPoint parameter buffer (GPU->GPU)
        VkBufferCopy paramCopy{0, 0, trainer->trainPoint().parameterBuffer().byteSize()};
        vkCmdCopyBuffer(cmd.vkCommandBuffer,
                        trainer->trainPoint().parameterBuffer().vkBuffer(),
                        gridPoint->parameterBuffer().vkBuffer(),
                        1, &paramCopy);
        VkBufferMemoryBarrier2 copyBar{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
        copyBar.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        copyBar.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        copyBar.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        copyBar.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        copyBar.buffer = gridPoint->parameterBuffer().vkBuffer();
        copyBar.size = VK_WHOLE_SIZE;
        VkDependencyInfo copyDep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        copyDep.bufferMemoryBarrierCount = 1;
        copyDep.pBufferMemoryBarriers = &copyBar;
        vkCmdPipelineBarrier2(cmd.vkCommandBuffer, &copyDep);

        // Forward-evaluate f_theta across all 16,384 grid points on GPU!
        Lu::ML::ExecutionContext gridCtx{};
        gridCtx.activeBatchSize = kGridCount;
        gridCtx.maxBatchSize = kGridCount;
        gridCtx.isTraining = false;
        gridCtx.frameIndex = frameIndex;
        gridPoint->recordExecute(cmd.vkCommandBuffer, gridCtx);

        Lu::ML::BarrierPlanner::recordComputeBarrier(cmd.vkCommandBuffer);

        // Render live probability field + scatter points -> ImageTensor (zero-copy UI!)
        boundaryImg.recordLayoutTransition(
            cmd.vkCommandBuffer,
            VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

        vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, visPipe);
        vkCmdBindDescriptorSets(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                                visLayout, 0, 1, &visSet, 0, nullptr);
        VisPC vpc{};
        vpc.logitsAddr = gridPoint->bufferTensor(fwdArch.outputIds()[0])->deviceAddress();
        vpc.ptsAddr = scatterPtsBuf.deviceAddress();
        vpc.labelsAddr = scatterLabelsBuf.deviceAddress();
        vpc.width = kGridDim;
        vpc.height = kGridDim;
        vpc.numClasses = kNumClasses;
        vpc.numPts = kNumSamples;
        vkCmdPushConstants(cmd.vkCommandBuffer, visLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(vpc), &vpc);
        vkCmdDispatch(cmd.vkCommandBuffer, (kGridDim + 15u) / 16u, (kGridDim + 15u) / 16u, 1u);

        boundaryImg.recordLayoutTransition(
            cmd.vkCommandBuffer,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

        // Readback scalar [meanLoss, accuracy]
        metricTickets[frameIndex] = readback.recordReadback(
            cmd.vkCommandBuffer, frameIndex,
            *trainer->trainPoint().bufferTensor(trainer->desc().lossOutputId),
            0, 2 * sizeof(float), ++seqCounter);
    }

    void shutdown() {
        if (!initialized) return;
        if (visPipe != VK_NULL_HANDLE) vkDestroyPipeline(Lu::Core::vkDevice, visPipe, nullptr);
        if (visLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(Lu::Core::vkDevice, visLayout, nullptr);
        if (visPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(Lu::Core::vkDevice, visPool, nullptr);
        if (visDsl != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(Lu::Core::vkDevice, visDsl, nullptr);
        visPipe = VK_NULL_HANDLE;
        visLayout = VK_NULL_HANDLE;
        visPool = VK_NULL_HANDLE;
        visDsl = VK_NULL_HANDLE;
        gridPoint.reset();
        gridSpace.reset();
        trainer.reset();
        boundaryImg.destroy();
        scatterLabelsBuf.destroy();
        scatterPtsBuf.destroy();
        gridCoordsBuf.destroy();
        readback.destroy();
        staging.destroy();
        initialized = false;
    }
};

struct Bootstrap {
    static inline std::shared_ptr<SharedState> shared{};
};

struct UiState {
    std::shared_ptr<SharedState> shared{};
    flecs::entity previewTex{};
    flecs::entity deviceLabel{};
    flecs::entity statsLabel{};
    flecs::entity accBar{};
    flecs::entity gradLabel{};
    std::array<flecs::entity, 4> datasetBtns{};
    std::array<flecs::entity, 4> speedBtns{};
    flecs::entity btnOpt{};
    flecs::entity btnPrec{};
    flecs::entity btnPlay{};
    bool smokeGradTriggered{false};
};

struct Section3UiModule {
    explicit Section3UiModule(flecs::world& world) {
        auto& st = world.ensure<UiState>();
        st.shared = Bootstrap::shared;

        st.previewTex = world.entity("ML::Sec3BoundaryImageTensor");
        if (st.shared) {
            st.shared->previewTexEntity.store(st.previewTex.id(), std::memory_order_release);
        }

        auto root = world.entity("Sec3Root")
            .set<Lu::Component::Transform2D>({.position = {30.f, 28.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1220.f, 680.f},
                .glass = true,
                .title = "Lu::ML Section 3 — Real-Time GPU Fréchet Adjoint MLP Playground (2 -> 64 -> 64 -> 2)"
            });

        // Left: Live 128x128 decision-boundary ImageTensor rendered at 520x520
        Lu::Component::UISurface imgSurf{};
        imgSurf.fill = {1.f, 1.f, 1.f, 1.f};
        imgSurf.border = Lu::UI::srgb(0.28f, 0.82f, 0.98f, 1.f);
        imgSurf.borderWidth = 2.0f;
        imgSurf.cornerRadius = 8.0f;

        world.entity("Sec3BoundaryPanel")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {24.f, 56.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {520.f, 520.f},
                .useThemeSurface = false,
                .surface = imgSurf,
                .texture = st.previewTex
            });

        // Playback controls below decision boundary (4 clean buttons)
        auto sh = st.shared;
        st.btnPlay = world.entity("Sec3BtnPlay")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {24.f, 594.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Train [Space]",
                .size = {142.f, 44.f},
                .onClicked = [sh](flecs::entity e) {
                    const bool next = !sh->playing.load();
                    sh->playing.store(next);
                    if (auto* b = e.try_get_mut<Lu::Component::UIButton>()) {
                        b->text = next ? "Pause [Space]" : "Train [Space]";
                        e.modified<Lu::Component::UIButton>();
                    }
                }
            });

        world.entity("Sec3BtnStep1")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {176.f, 594.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Step +1 [S]",
                .size = {112.f, 44.f},
                .onClicked = [sh](flecs::entity) {
                    sh->playing.store(false);
                    sh->pendingManualSteps.fetch_add(1u);
                }
            });

        world.entity("Sec3BtnStep10")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {298.f, 594.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Step +10 [T]",
                .size = {118.f, 44.f},
                .onClicked = [sh](flecs::entity) {
                    sh->playing.store(false);
                    sh->pendingManualSteps.fetch_add(10u);
                }
            });

        world.entity("Sec3BtnReset")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {426.f, 594.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Reset [R]",
                .size = {118.f, 44.f},
                .onClicked = [sh](flecs::entity) {
                    sh->playing.store(false);
                    sh->resetRequested.store(true);
                }
            });

        // Right column: Direct Distribution Selector, Training Speed, Controls & Telemetry
        auto right = world.entity("Sec3RightPanel")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {568.f, 56.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {628.f, 582.f},
                .glass = true,
                .title = "Distribution, Speed & Fréchet Adjoint Telemetry"
            });

        st.deviceLabel = world.entity("Sec3DeviceLabel")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 48.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Initializing GPU...",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.65f, 0.85f, 1.0f, 1.f),
                .maxWidth = 588.f
            });

        // Row 1: Direct 4-button Radio Selector for Distributions (auto-pauses at Step 0!)
        world.entity("Sec3DistHdr")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 80.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Distribution (switches & resets paused at Step 0):",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.80f, 0.86f, 0.94f, 1.f)
            });

        const char* distLabels[4] = {"2-Spiral", "Checker", "Rings", "XOR"};
        for (uint32_t i = 0; i < 4u; ++i) {
            st.datasetBtns[i] = world.entity(("Sec3DistBtn_" + std::to_string(i)).c_str())
                .child_of(right)
                .set<Lu::Component::Transform2D>({.position = {20.f + i * 149.f, 104.f}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = distLabels[i],
                    .selected = (i == 0u),
                    .mode = Lu::Component::UIButtonMode::Radio,
                    .radioGroup = 1u,
                    .size = {141.f, 38.f},
                    .onClicked = [sh, i](flecs::entity) {
                        sh->playing.store(false);
                        sh->datasetIdx.store(i);
                    }
                });
        }

        // Row 2: Direct 4-button Radio Selector for Training Speed
        world.entity("Sec3SpeedHdr")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 154.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Training Speed (paced so you can watch learning live):",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.80f, 0.86f, 0.94f, 1.f)
            });

        const char* speedLabels[4] = {"Slow 15/s", "Med 60/s", "Fast 240/s", "Turbo"};
        for (uint32_t i = 0; i < 4u; ++i) {
            st.speedBtns[i] = world.entity(("Sec3SpeedBtn_" + std::to_string(i)).c_str())
                .child_of(right)
                .set<Lu::Component::Transform2D>({.position = {20.f + i * 149.f, 178.f}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = speedLabels[i],
                    .selected = (i == 1u),
                    .mode = Lu::Component::UIButtonMode::Radio,
                    .radioGroup = 2u,
                    .size = {141.f, 38.f},
                    .onClicked = [sh, i](flecs::entity) {
                        sh->speedIdx.store(i);
                    }
                });
        }

        // Row 3: Optimizer, GEMM Precision, and Fréchet Gradient Check
        st.btnOpt = world.entity("Sec3BtnOpt")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 234.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Optimizer: AdamW [O]",
                .size = {190.f, 40.f},
                .onClicked = [sh](flecs::entity e) {
                    const uint32_t next = (sh->optimizerIdx.load() + 1u) % 2u;
                    sh->optimizerIdx.store(next);
                    if (auto* b = e.try_get_mut<Lu::Component::UIButton>()) {
                        b->text = (next == 0u) ? "Optimizer: AdamW [O]" : "Optimizer: SGD+Mom [O]";
                        e.modified<Lu::Component::UIButton>();
                    }
                }
            });

        st.btnPrec = world.entity("Sec3BtnPrec")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {219.f, 234.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "GEMM: FP32 [P]",
                .size = {190.f, 40.f},
                .onClicked = [sh](flecs::entity e) {
                    const uint32_t next = (sh->precisionIdx.load() + 1u) % 2u;
                    sh->precisionIdx.store(next);
                    sh->playing.store(false);
                    sh->rebuildRequested.store(true);
                    if (auto* b = e.try_get_mut<Lu::Component::UIButton>()) {
                        b->text = (next == 0u) ? "GEMM: FP32 [P]" : "GEMM: CoopMat [P]";
                        e.modified<Lu::Component::UIButton>();
                    }
                }
            });

        world.entity("Sec3BtnGradCheck")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {418.f, 234.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Grad Check [G]",
                .size = {190.f, 40.f},
                .onClicked = [sh](flecs::entity) {
                    sh->gradCheckRequested.store(true);
                }
            });

        st.statsLabel = world.entity("Sec3StatsLabel")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 300.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Step: 0 (Paused) | Loss: --- | Accuracy: ---",
                .fontSize = 18.f,
                .color = Lu::UI::srgb(0.32f, 0.94f, 0.64f, 1.f),
                .maxWidth = 588.f
            });

        st.accBar = world.entity("Sec3AccBar")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 344.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIProgressBar{
                .value = 0.5f,
                .size = {588.f, 32.f},
                .label = "Live Classification Accuracy"
            });

        st.gradLabel = world.entity("Sec3GradLabel")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 404.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Press [G] or Grad Check to verify GPU Frechet Adjoint",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.95f, 0.88f, 0.55f, 1.f),
                .maxWidth = 588.f
            });

        world.system("Sec3UiTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* st = w.try_get_mut<UiState>();
                if (!st || !st->shared) return;

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyO)) {
                        const uint32_t next = (st->shared->optimizerIdx.load() + 1u) % 2u;
                        st->shared->optimizerIdx.store(next);
                        if (auto* b = st->btnOpt.try_get_mut<Lu::Component::UIButton>()) {
                            b->text = (next == 0u) ? "Optimizer: AdamW [O]" : "Optimizer: SGD+Mom [O]";
                            st->btnOpt.modified<Lu::Component::UIButton>();
                        }
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                        const uint32_t next = (st->shared->precisionIdx.load() + 1u) % 2u;
                        st->shared->precisionIdx.store(next);
                        st->shared->playing.store(false);
                        st->shared->rebuildRequested.store(true);
                        if (auto* b = st->btnPrec.try_get_mut<Lu::Component::UIButton>()) {
                            b->text = (next == 0u) ? "GEMM: FP32 [P]" : "GEMM: CoopMat [P]";
                            st->btnPrec.modified<Lu::Component::UIButton>();
                        }
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) {
                        st->shared->playing.store(!st->shared->playing.load());
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyS)) {
                        st->shared->playing.store(false);
                        st->shared->pendingManualSteps.fetch_add(1u);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyT)) {
                        st->shared->playing.store(false);
                        st->shared->pendingManualSteps.fetch_add(10u);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyR)) {
                        st->shared->playing.store(false);
                        st->shared->resetRequested.store(true);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyG)) {
                        st->shared->gradCheckRequested.store(true);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }

                // Keep Train/Pause button label synced when switching dataset/Reset auto-pauses
                if (st->btnPlay.is_alive()) {
                    const char* expected = st->shared->playing.load() ? "Pause [Space]" : "Train [Space]";
                    if (auto* b = st->btnPlay.try_get_mut<Lu::Component::UIButton>()) {
                        if (b->text != expected) {
                            b->text = expected;
                            st->btnPlay.modified<Lu::Component::UIButton>();
                        }
                    }
                }

                float loss = 0.f, acc = 0.f;
                uint64_t step = 0;
                std::string devStr, gradStr;
                {
                    std::lock_guard<std::mutex> lock(st->shared->mutex);
                    loss = st->shared->loss;
                    acc = st->shared->accuracy;
                    step = st->shared->stepCount;
                    devStr = st->shared->deviceLine;
                    gradStr = st->shared->gradCheckSummary;
                }

                if (!devStr.empty() && st->deviceLabel.is_alive()) {
                    if (auto* l = st->deviceLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != devStr) {
                            l->text = devStr;
                            st->deviceLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }
                if (st->statsLabel.is_alive()) {
                    char buf[256];
                    std::snprintf(buf, sizeof(buf),
                        "Step: %llu (%s) | Loss: %.4f | Accuracy: %.1f%%",
                        static_cast<unsigned long long>(step),
                        st->shared->playing.load() ? "Training" : "Paused",
                        loss, acc * 100.0f);
                    if (auto* l = st->statsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != buf) {
                            l->text = buf;
                            st->statsLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                    if (auto* bar = st->accBar.try_get_mut<Lu::Component::UIProgressBar>()) {
                        bar->value = acc;
                        st->accBar.modified<Lu::Component::UIProgressBar>();
                    }
                }
                if (st->gradLabel.is_alive()) {
                    if (auto* l = st->gradLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != gradStr) {
                            l->text = gradStr;
                            st->gradLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }

                // Automated smoke test: enable Turbo + Train, run Fréchet check, verify >92% accuracy
                if (st->shared->smokeMode.load()) {
                    if (!st->smokeGradTriggered && step >= 4) {
                        st->smokeGradTriggered = true;
                        st->shared->gradCheckRequested.store(true);
                    }
                    if (st->smokeGradTriggered && step >= 200 && acc >= 0.92f) {
                        std::cout << "[SmokeTest PASS] 2-Spiral MLP converged on GPU! step=" << step
                                  << " loss=" << loss << " acc=" << (acc * 100.0f) << "%\n";
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }
            });
    }
};

} // namespace MLSec3Demo

int main(int argc, char** argv) {
    auto shared = std::make_shared<MLSec3Demo::SharedState>();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--smoke" || arg == "--verify-grad") {
            shared->smokeMode.store(true);
            shared->playing.store(true);
            shared->speedIdx.store(3u); // Turbo for fast automated smoke test
        }
    }

    auto gpu = std::make_shared<MLSec3Demo::PlaygroundGpuState>();
    MLSec3Demo::Bootstrap::shared = shared;

    Lu::App("LuEngine — ML Section 3: GPU Fréchet Adjoint MLP Playground", false, 1280, 740)
        .useDefaultUI(MLSec3Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
        .setGamePreRenderComputeHook(
            [gpu, shared](uint32_t frameIndex, const Lu::Core::Command& cmd,
                          Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty) {
                gpu->recordFrame(frameIndex, cmd, textures, markDescriptorsDirty, *shared);
            },
            [gpu]() {
                gpu->shutdown();
            })
        .importModule<MLSec3Demo::Section3UiModule>()
        .run();

    MLSec3Demo::Bootstrap::shared.reset();
    return 0;
}
