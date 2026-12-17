#include "App.hpp"
#include "LevelScope.hpp"
#include "LevelTransition.hpp"
#include "MLAdjoint.hpp"
#include "MLConvOps.hpp"
#include "MLDeviceCapabilities.hpp"
#include "MLLeNet.hpp"
#include "MLProceduralGlyphs.hpp"
#include "Shader.hpp"

#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "UILabel.hpp"
#include "UIPanel.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "component/InputState.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>

namespace MLSec5Demo {

static constexpr uint32_t kImgSize = 32u;
static constexpr uint32_t kBatchSize = 32u;

static std::string findUiFont() {
    for (const char* p : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "C:/Windows/Fonts/consola.ttf"}) {
        if (std::filesystem::exists(p)) return p;
    }
    return "";
}

struct Top3Entry {
    char  ch{'?'};
    float prob{0.0f};
};

struct SharedState {
    std::mutex mutex;

    // Device & dataset info
    std::string deviceLine{};
    uint32_t loadedFonts{0};
    uint64_t totalParams{0};

    // Training telemetry
    uint64_t stepCount{0};
    float trainLoss{0.0f};
    float trainAcc{0.0f};
    float valAcc{0.0f};
    float samplesPerSec{0.0f};

    // Evaluation state
    bool hasEvalResult{false};
    char solutionChar{'?'};
    char guessChar{'?'};
    bool lastCorrect{false};
    uint64_t evalResultSeq{0};
    std::array<Top3Entry, 3> top3{};
    std::string benchmarkSummary{"Click [Run 100-Sample Benchmark] to measure held-out accuracy"};
    float lastBenchmarkAcc{-1.0f};
    uint64_t benchmarkSeq{0};

    // Control flags (atomics for lock-free UI <-> RenderThread communication)
    std::atomic<uint32_t> datasetMode{0};    // 0=Digits 0-9, 1=Letters A-Z
    std::atomic<uint32_t> optimizerIdx{0};   // 0=AdamW, 1=SGD+Mom
    std::atomic<uint32_t> precisionIdx{0};   // 0=FP32 Tiled, 1=CoopMat FP16->32
    std::atomic<uint32_t> speedIdx{2};       // 0=Slow(10/s), 1=Med(40/s), 2=Fast(160/s), 3=Turbo(Max)
    std::atomic<bool> playing{false};        // Start PAUSED at Step 0
    std::atomic<bool> inEvalLevel{false};
    std::atomic<uint32_t> pendingManualSteps{0};
    std::atomic<bool> resetRequested{false};
    std::atomic<bool> rebuildRequested{false};
    std::atomic<bool> genNewGlyphRequested{true};
    std::atomic<bool> executeEvalRequested{false};
    std::atomic<bool> benchmarkRequested{false};
    std::atomic<bool> smokeMode{false};

    // Persistent external ImageTensor entities (survive RequestLevelTransition!)
    std::atomic<flecs::entity_t> batchPreviewTexEnt{0};
    std::atomic<flecs::entity_t> evalGlyphTexEnt{0};
    std::atomic<flecs::entity_t> evalConv1TexEnt{0};
};

// =============================================================================
// GPU State owned on the Active Render Thread (persists across Level Transitions)
// =============================================================================
struct StudioGpuState {
    struct VisPC {
        uint64_t bufAddr;
        uint32_t channels;
        uint32_t mapH;
        uint32_t mapW;
        uint32_t gridCols;
        uint32_t gridRows;
        uint32_t padPx;
        uint32_t outW;
        uint32_t outH;
        uint32_t mode;
        float    scale;
        float    bias;
        uint32_t pad;
    };
    static_assert(sizeof(VisPC) == 56u);

    bool initialized{false};
    bool texturesRegistered{false};
    uint32_t seedCounter{42u};
    uint64_t seqCounter{0};

    Lu::ML::MLDeviceCapabilities caps{};
    Lu::ML::StagingRing staging{};
    Lu::ML::ReadbackRing readback{};
    std::unique_ptr<Lu::ML::ProceduralGlyphGenerator> glyphGen{};

    // Training model (batchSize = kBatchSize = 32)
    Lu::ML::ComputationalGraphArchitecture fwdArch{};
    std::unique_ptr<Lu::ML::DifferentiableTrainer> trainer{};

    // Single-sample inference + Conv1 inspection model (batchSize = 1, shares trained theta!)
    Lu::ML::TrainingGraphDesc evalDesc{};
    std::shared_ptr<Lu::ML::FunctionSpace> evalSpace{};
    std::unique_ptr<Lu::ML::FunctionPoint> evalPoint{};
    Lu::ML::TensorId evalConv1ActId{Lu::ML::kInvalidTensorId};

    // 3 zero-copy ImageTensors:
    //   [0] batchPreviewImg : 4x4 grid of 32x32 training glyphs (134x134)
    //   [1] evalGlyphImg    : single 32x32 evaluation glyph
    //   [2] evalConv1Img    : 3x2 grid of 28x28 Conv1 feature maps (88x58)
    Lu::ML::ImageTensor batchPreviewImg{};
    Lu::ML::ImageTensor evalGlyphImg{};
    Lu::ML::ImageTensor evalConv1Img{};

    VkDescriptorSetLayout visDsl{VK_NULL_HANDLE};
    VkDescriptorPool visPool{VK_NULL_HANDLE};
    std::array<VkDescriptorSet, 3> visSets{};
    VkPipelineLayout visLayout{VK_NULL_HANDLE};
    VkPipeline visPipe{VK_NULL_HANDLE};

    // Pending single-sample evaluation glyph
    Lu::ML::GlyphSample currentEvalSample{};
    bool needParamReset{true};
    bool needInitialBatchPreview{true};
    bool needEvalUpload{true};
    bool needWeightsSync{true};

    // Per-frame readback tickets for training metrics
    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> trainMetricTickets{};
    std::array<bool, Lu::Core::MAX_FRAMES_IN_FLIGHT> trainMetricIsVal{};
    // Per-frame readback tickets for single-sample eval Softmax probabilities
    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> evalProbTickets{};
    std::array<char, Lu::Core::MAX_FRAMES_IN_FLIGHT> evalTicketSolution{};
    std::array<uint32_t, Lu::Core::MAX_FRAMES_IN_FLIGHT> evalTicketNumClasses{};

    double stepAccumulator{0.0};
    uint64_t samplesWindowCount{0};
    std::chrono::steady_clock::time_point lastFrameTime{std::chrono::steady_clock::now()};
    std::chrono::steady_clock::time_point lastThroughputTime{std::chrono::steady_clock::now()};

    void createVisPipeline() {
        VkDescriptorSetLayoutBinding b{};
        b.binding = 0;
        b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

        VkDescriptorSetLayoutCreateInfo dslInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dslInfo.bindingCount = 1;
        dslInfo.pBindings = &b;
        LU_CHECK_VULKAN(vkCreateDescriptorSetLayout(Lu::Core::vkDevice, &dslInfo, nullptr, &visDsl), "Sec5", "dsl");

        VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VisPC)};
        VkPipelineLayoutCreateInfo plInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts = &visDsl;
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges = &pcRange;
        LU_CHECK_VULKAN(vkCreatePipelineLayout(Lu::Core::vkDevice, &plInfo, nullptr, &visLayout), "Sec5", "pl");

        Lu::Core::Shader sh("shader/ml/ml_feature_map_vis.comp.spv");
        VkShaderModule mod = sh.createShaderModule();
        VkComputePipelineCreateInfo cpInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpInfo.stage.module = mod;
        cpInfo.stage.pName = "main";
        cpInfo.layout = visLayout;
        LU_CHECK_VULKAN(vkCreateComputePipelines(Lu::Core::vkDevice, VK_NULL_HANDLE, 1, &cpInfo, nullptr, &visPipe), "Sec5", "pipe");
        vkDestroyShaderModule(Lu::Core::vkDevice, mod, nullptr);

        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 3;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &ps;
        LU_CHECK_VULKAN(vkCreateDescriptorPool(Lu::Core::vkDevice, &poolInfo, nullptr, &visPool), "Sec5", "pool");

        std::array<VkDescriptorSetLayout, 3> layouts{visDsl, visDsl, visDsl};
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = visPool;
        ai.descriptorSetCount = 3;
        ai.pSetLayouts = layouts.data();
        LU_CHECK_VULKAN(vkAllocateDescriptorSets(Lu::Core::vkDevice, &ai, visSets.data()), "Sec5", "allocSets");

        std::array<Lu::ML::ImageTensor*, 3> imgs{&batchPreviewImg, &evalGlyphImg, &evalConv1Img};
        for (size_t i = 0; i < 3; ++i) {
            VkDescriptorImageInfo imgInfo{};
            imgInfo.imageView = imgs[i]->vkImageView();
            imgInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = visSets[i];
            w.dstBinding = 0;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w.pImageInfo = &imgInfo;
            vkUpdateDescriptorSets(Lu::Core::vkDevice, 1, &w, 0, nullptr);
        }
    }

    void dispatchVis(VkCommandBuffer cmd, size_t slotIdx, Lu::ML::ImageTensor& img,
                     uint64_t bufAddr, uint32_t channels, uint32_t mapH, uint32_t mapW,
                     uint32_t gridCols, uint32_t gridRows, uint32_t padPx,
                     uint32_t mode, float scale, float bias) {
        img.recordLayoutTransition(
            cmd, VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, visPipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, visLayout, 0, 1, &visSets[slotIdx], 0, nullptr);

        VisPC pc{};
        pc.bufAddr = bufAddr;
        pc.channels = channels;
        pc.mapH = mapH;
        pc.mapW = mapW;
        pc.gridCols = gridCols;
        pc.gridRows = gridRows;
        pc.padPx = padPx;
        pc.outW = img.extent().width;
        pc.outH = img.extent().height;
        pc.mode = mode;
        pc.scale = scale;
        pc.bias = bias;
        vkCmdPushConstants(cmd, visLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (pc.outW + 15u) / 16u, (pc.outH + 15u) / 16u, 1u);

        img.recordLayoutTransition(
            cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    void buildModel(SharedState& shared) {
        const auto mode = (shared.datasetMode.load() == 1u)
            ? Lu::ML::GlyphDatasetMode::LettersAToZ
            : Lu::ML::GlyphDatasetMode::Digits0To9;
        glyphGen->setMode(mode);

        Lu::ML::LeNet5Config cfg{};
        cfg.name = (mode == Lu::ML::GlyphDatasetMode::Digits0To9) ? "LeNet5_Digits" : "LeNet5_Letters";
        cfg.numClasses = glyphGen->numClasses();
        cfg.inputSize = kImgSize;
        cfg.useTanh = true;
        cfg.poolKind = Lu::ML::LeNetPoolKind::AvgPool;
        cfg.useBatchNorm = false;
        cfg.precision = (shared.precisionIdx.load() == 1u)
            ? Lu::ML::GemmPrecision::CoopMatFP16ToFP32
            : Lu::ML::GemmPrecision::FP32Tiled;

        fwdArch = Lu::ML::LeNetBuilder::buildLeNet5(cfg);
        trainer = std::make_unique<Lu::ML::DifferentiableTrainer>(
            fwdArch, Lu::ML::LossKind::SoftmaxCrossEntropy, kBatchSize, Lu::ML::InitKind::XavierUniform, seedCounter);
        trainer->adamW().config().lr = 3.0e-3f;
        trainer->adamW().config().weightDecay = 1.0e-4f;
        trainer->sgd().config().lr = 3.0e-2f;
        trainer->sgd().config().momentum = 0.9f;

        // Build single-sample eval graph with pinned Conv1 activations
        evalDesc = Lu::ML::AdjointGraphBuilder::buildTrainingGraph(fwdArch, Lu::ML::LossKind::SoftmaxCrossEntropy);
        evalConv1ActId = evalDesc.trainArch.findTensorByName("conv1_act_out0");
        if (evalConv1ActId != Lu::ML::kInvalidTensorId) evalDesc.trainArch.markOutput(evalConv1ActId);
        evalSpace = Lu::ML::FunctionSpaceFunctor::realize(evalDesc.trainArch);
        evalPoint = std::make_unique<Lu::ML::FunctionPoint>(evalSpace, /*maxBatchSize=*/1u);

        currentEvalSample = glyphGen->generateRandomSample(/*fromValidationStream=*/true, /*applyAugment=*/true);
        needParamReset = true;
        needInitialBatchPreview = true;
        needEvalUpload = true;
        needWeightsSync = true;

        for (auto& t : trainMetricTickets) t = {};
        for (auto& t : evalProbTickets) t = {};

        {
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.totalParams = trainer->trainPoint().space()->parameterSpace().totalElements;
            shared.stepCount = 0;
            shared.trainLoss = 0.f;
            shared.trainAcc = 0.f;
            shared.valAcc = 0.f;
            shared.hasEvalResult = false;
            shared.solutionChar = currentEvalSample.glyphChar;
            shared.guessChar = '?';
            shared.lastBenchmarkAcc = -1.f;
        }
    }

    // Runs a synchronous 100-sample held-out validation benchmark on GPU.
    void runBenchmark100(SharedState& shared) {
        vkDeviceWaitIdle(Lu::Core::vkDevice);
        Lu::Core::Command cmd;
        constexpr uint32_t kTotalSamples = 100u;
        uint32_t correctCount = 0u;

        // Evaluate in batches of 25 (4 GPU dispatches = 100 fresh held-out samples)
        for (uint32_t b = 0; b < 4u; ++b) {
            auto batch = glyphGen->generateBatch(25u, /*fromValidationStream=*/true, /*applyAugment=*/true);

            cmd.waitForFence();
            cmd.begin();
            staging.beginFrame(0);
            readback.beginFrame(0);

            staging.uploadToBuffer(cmd.vkCommandBuffer, 0,
                batch.images.data(), batch.images.size() * sizeof(float),
                *trainer->trainPoint().bufferTensor(trainer->desc().inputId));
            staging.uploadToBuffer(cmd.vkCommandBuffer, 0,
                batch.labels.data(), batch.labels.size() * sizeof(uint32_t),
                *trainer->trainPoint().bufferTensor(trainer->desc().targetId));

            trainer->recordForwardAndAdjoint(cmd.vkCommandBuffer, 25u, 0, /*isTraining=*/false);
            auto tkt = readback.recordReadback(
                cmd.vkCommandBuffer, 0,
                *trainer->trainPoint().bufferTensor(trainer->desc().lossOutputId),
                0, 2u * sizeof(float), ++seqCounter);

            cmd.end();
            cmd.submit();
            cmd.waitForFence();

            float metrics[2] = {0.f, 0.f};
            readback.readTyped<float>(tkt, metrics, 2);
            correctCount += static_cast<uint32_t>(std::lround(metrics[1] * 25.0f));
        }

        const float acc = static_cast<float>(correctCount) / static_cast<float>(kTotalSamples);
        char buf[160];
        std::snprintf(buf, sizeof(buf),
            "100-Sample Held-Out Benchmark: %u / %u correct (%.1f%%)",
            correctCount, kTotalSamples, acc * 100.0f);
        std::cout << "[LeNet5 Studio] " << buf << "\n";

        {
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.benchmarkSummary = buf;
            shared.lastBenchmarkAcc = acc;
            shared.benchmarkSeq++;
        }
    }

    void init(SharedState& shared) {
        caps = Lu::ML::QueryDeviceCapabilities();
        staging = Lu::ML::StagingRing(16ull * 1024ull * 1024ull);
        readback = Lu::ML::ReadbackRing(512ull * 1024ull);

        Lu::ML::GlyphAugmentConfig aug{};
        aug.maxRotationDeg = 14.0f;
        aug.minScale = 0.86f;
        aug.maxScale = 1.14f;
        aug.maxTranslatePx = 2.2f;
        aug.maxShear = 0.10f;
        aug.strokeJitterProb = 0.30f;
        aug.noiseStddev = 0.025f;
        aug.normalizeSigned = true;
        glyphGen = std::make_unique<Lu::ML::ProceduralGlyphGenerator>(
            Lu::ML::GlyphDatasetMode::Digits0To9, kImgSize, aug, 1001u, 99991u);

        batchPreviewImg = Lu::ML::ImageTensor::create2D(4 * 32 + 3 * 2, 4 * 32 + 3 * 2, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);
        evalGlyphImg    = Lu::ML::ImageTensor::create2D(32, 32, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);
        evalConv1Img    = Lu::ML::ImageTensor::create2D(3 * 28 + 2 * 2, 2 * 28 + 1 * 2, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);

        createVisPipeline();
        buildModel(shared);

        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "GPU: %s | CoopMat KHR: %s | FreeType Fonts: %u | Zero VK_NV_*",
            caps.deviceName.c_str(),
            caps.supportsCooperativeMatrixKHR ? "YES (16x16x16)" : "NO",
            glyphGen->loadedFontCount());
        {
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.deviceLine = buf;
            shared.loadedFonts = glyphGen->loadedFontCount();
        }
        initialized = true;
    }

    void recordFrame(uint32_t frameIndex, const Lu::Core::Command& cmdObj,
                     Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty,
                     SharedState& shared) {
        VkCommandBuffer cmd = cmdObj.vkCommandBuffer;
        if (!initialized) {
            init(shared);
        }

        // Register all 3 persistent ImageTensors once
        if (!texturesRegistered) {
            const auto eBatch = shared.batchPreviewTexEnt.load(std::memory_order_acquire);
            const auto eGlyph = shared.evalGlyphTexEnt.load(std::memory_order_acquire);
            const auto eConv1 = shared.evalConv1TexEnt.load(std::memory_order_acquire);
            if (eBatch != 0 && eGlyph != 0 && eConv1 != 0) {
                Lu::Core::TextureParameters tp{};
                tp.minFilter = VK_FILTER_NEAREST;
                tp.magFilter = VK_FILTER_NEAREST;
                tp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                tp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                tp.anisotropyEnable = VK_FALSE;

                textures.registerExternalImageView(eBatch, batchPreviewImg.extent().width, batchPreviewImg.extent().height, batchPreviewImg.vkFormat(), batchPreviewImg.vkImage(), batchPreviewImg.vkImageView(), tp);
                textures.registerExternalImageView(eGlyph, evalGlyphImg.extent().width, evalGlyphImg.extent().height, evalGlyphImg.vkFormat(), evalGlyphImg.vkImage(), evalGlyphImg.vkImageView(), tp);
                textures.registerExternalImageView(eConv1, evalConv1Img.extent().width, evalConv1Img.extent().height, evalConv1Img.vkFormat(), evalConv1Img.vkImage(), evalConv1Img.vkImageView(), tp);
                texturesRegistered = true;
                markDescriptorsDirty = true;
            }
        }

        // Harvest completed training/val metrics from previous flight of this frame slot
        if (trainMetricTickets[frameIndex].valid()) {
            float m[2] = {0.f, 0.f};
            readback.readTyped<float>(trainMetricTickets[frameIndex], m, 2);
            std::lock_guard<std::mutex> lk(shared.mutex);
            if (trainMetricIsVal[frameIndex]) {
                shared.valAcc = m[1];
            } else {
                shared.trainLoss = m[0];
                shared.trainAcc = m[1];
            }
            shared.stepCount = trainer->stepCount();
            trainMetricTickets[frameIndex] = {};
        }

        // Harvest completed single-sample evaluation Softmax probabilities
        if (evalProbTickets[frameIndex].valid()) {
            const uint32_t nc = evalTicketNumClasses[frameIndex];
            std::vector<float> probs(nc, 0.0f);
            readback.readTyped<float>(evalProbTickets[frameIndex], probs.data(), nc);

            std::vector<uint32_t> order(nc);
            std::iota(order.begin(), order.end(), 0u);
            std::partial_sort(order.begin(), order.begin() + std::min<uint32_t>(3u, nc), order.end(),
                [&](uint32_t a, uint32_t b) { return probs[a] > probs[b]; });

            const char sol = evalTicketSolution[frameIndex];
            const char guess = glyphGen->labelToChar(order[0]);

            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.hasEvalResult = true;
            shared.solutionChar = sol;
            shared.guessChar = guess;
            shared.lastCorrect = (sol == guess);
            shared.evalResultSeq++;
            for (uint32_t k = 0; k < 3u && k < nc; ++k) {
                shared.top3[k] = Top3Entry{glyphGen->labelToChar(order[k]), probs[order[k]]};
            }
            evalProbTickets[frameIndex] = {};
        }

        // Handle rebuild / reset / benchmark requests safely
        if (shared.rebuildRequested.exchange(false)) {
            vkDeviceWaitIdle(Lu::Core::vkDevice);
            buildModel(shared);
        }
        if (shared.resetRequested.exchange(false)) {
            seedCounter += 17u;
            needParamReset = true;
            needInitialBatchPreview = true;
            needWeightsSync = true;
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.stepCount = 0;
            shared.trainLoss = 0.f;
            shared.trainAcc = 0.f;
            shared.valAcc = 0.f;
        }
        if (shared.benchmarkRequested.exchange(false)) {
            runBenchmark100(shared);
        }
        if (shared.genNewGlyphRequested.exchange(false)) {
            currentEvalSample = glyphGen->generateRandomSample(/*fromValidationStream=*/true, /*applyAugment=*/true);
            needEvalUpload = true;
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.solutionChar = currentEvalSample.glyphChar;
            shared.hasEvalResult = false;
            shared.guessChar = '?';
        }

        staging.beginFrame(frameIndex);
        readback.beginFrame(frameIndex);

        if (needParamReset) {
            trainer->recordResetParameters(cmd, staging, frameIndex, Lu::ML::InitKind::XavierUniform, seedCounter);
            needParamReset = false;
            needWeightsSync = true;
        }

        const auto now = std::chrono::steady_clock::now();
        const double dt = std::clamp(std::chrono::duration<double>(now - lastFrameTime).count(), 0.0, 0.1);
        lastFrameTime = now;

        const bool inEval = shared.inEvalLevel.load();

        // --- Mode A/B Paced Training in Optimization Level ---
        if (!inEval) {
            trainer->optimizerKind() = (shared.optimizerIdx.load() == 1u)
                ? Lu::ML::DifferentiableTrainer::OptimizerKind::SGD
                : Lu::ML::DifferentiableTrainer::OptimizerKind::AdamW;

            uint32_t stepsToRun = shared.pendingManualSteps.exchange(0u);
            if (shared.playing.load()) {
                const uint32_t spd = shared.speedIdx.load();
                if (spd == 3u) {
                    stepsToRun = std::max(stepsToRun, 4u); // Turbo burst: 4 batches (128 samples) per frame!
                } else {
                    static constexpr double kRates[3] = {10.0, 40.0, 160.0};
                    stepAccumulator += dt * kRates[std::min(spd, 2u)];
                    const uint32_t due = static_cast<uint32_t>(stepAccumulator);
                    stepAccumulator -= static_cast<double>(due);
                    stepsToRun += std::min(due, 4u);
                }
            } else {
                stepAccumulator = 0.0;
            }

            if (stepsToRun > 0) {
                for (uint32_t s = 0; s < stepsToRun; ++s) {
                    auto batch = glyphGen->generateBatch(kBatchSize, /*fromValidationStream=*/false, /*applyAugment=*/true);
                    staging.uploadToBuffer(cmd, frameIndex,
                        batch.images.data(), batch.images.size() * sizeof(float),
                        *trainer->trainPoint().bufferTensor(trainer->desc().inputId));
                    staging.uploadToBuffer(cmd, frameIndex,
                        batch.labels.data(), batch.labels.size() * sizeof(uint32_t),
                        *trainer->trainPoint().bufferTensor(trainer->desc().targetId));

                    trainer->recordTrainStep(cmd, kBatchSize, frameIndex);
                    samplesWindowCount += kBatchSize;
                }
                needWeightsSync = true;

                // Visualize first 16 glyphs of the latest mini-batch into batchPreviewImg (4x4 grid)
                dispatchVis(cmd, 0, batchPreviewImg,
                    trainer->trainPoint().resolveTensorView(trainer->desc().inputId, kBatchSize).deviceAddress,
                    16, 32, 32, 4, 4, 2, /*Grayscale*/ 2u, 0.5f, 0.5f);

                // Every 8th step run a held-out validation batch to keep Val Accuracy live & unbiased!
                const bool runValNow = (trainer->stepCount() % 8u == 0u);
                if (runValNow) {
                    auto valBatch = glyphGen->generateBatch(kBatchSize, /*fromValidationStream=*/true, /*applyAugment=*/true);
                    staging.uploadToBuffer(cmd, frameIndex,
                        valBatch.images.data(), valBatch.images.size() * sizeof(float),
                        *trainer->trainPoint().bufferTensor(trainer->desc().inputId));
                    staging.uploadToBuffer(cmd, frameIndex,
                        valBatch.labels.data(), valBatch.labels.size() * sizeof(uint32_t),
                        *trainer->trainPoint().bufferTensor(trainer->desc().targetId));
                    trainer->recordForwardAndAdjoint(cmd, kBatchSize, frameIndex, /*isTraining=*/false);
                }

                trainMetricIsVal[frameIndex] = runValNow;
                trainMetricTickets[frameIndex] = readback.recordReadback(
                    cmd, frameIndex,
                    *trainer->trainPoint().bufferTensor(trainer->desc().lossOutputId),
                    0, 2u * sizeof(float), ++seqCounter);
            } else if (needInitialBatchPreview) {
                // Show one static sample batch preview while paused at Step 0
                needInitialBatchPreview = false;
                auto previewBatch = glyphGen->generateBatch(16u, /*fromValidationStream=*/true, /*applyAugment=*/true);
                staging.uploadToBuffer(cmd, frameIndex,
                    previewBatch.images.data(), previewBatch.images.size() * sizeof(float),
                    *trainer->trainPoint().bufferTensor(trainer->desc().inputId));
                dispatchVis(cmd, 0, batchPreviewImg,
                    trainer->trainPoint().resolveTensorView(trainer->desc().inputId, 16u).deviceAddress,
                    16, 32, 32, 4, 4, 2, /*Grayscale*/ 2u, 0.5f, 0.5f);
            }

            const double tpElapsed = std::chrono::duration<double>(now - lastThroughputTime).count();
            if (tpElapsed >= 0.4) {
                const float sps = static_cast<float>(static_cast<double>(samplesWindowCount) / tpElapsed);
                samplesWindowCount = 0;
                lastThroughputTime = now;
                std::lock_guard<std::mutex> lk(shared.mutex);
                shared.samplesPerSec = sps;
            }
        }

        // --- Single-Sample Interactive Evaluation (Evaluation Level) ---
        if (needEvalUpload) {
            staging.uploadToBuffer(cmd, frameIndex,
                currentEvalSample.pixels.data(), currentEvalSample.pixels.size() * sizeof(float),
                *evalPoint->bufferTensor(evalDesc.inputId));
            staging.uploadToBuffer(cmd, frameIndex,
                &currentEvalSample.label, sizeof(uint32_t),
                *evalPoint->bufferTensor(evalDesc.targetId));

            // Immediately display the generated glyph in evalGlyphImg (zero-copy!)
            dispatchVis(cmd, 1, evalGlyphImg,
                evalPoint->resolveTensorView(evalDesc.inputId, 1u).deviceAddress,
                1, 32, 32, 1, 1, 0, /*Grayscale*/ 2u, 0.5f, 0.5f);
            needEvalUpload = false;
        }

        if (shared.executeEvalRequested.exchange(false)) {
            if (needWeightsSync) {
                // Fast GPU-to-GPU copy of trained theta -> evalPoint (zero CPU round-trip!)
                VkBufferCopy region{};
                region.size = trainer->trainPoint().parameterBuffer().byteSize();
                vkCmdCopyBuffer(cmd,
                    trainer->trainPoint().parameterBuffer().vkBuffer(),
                    evalPoint->parameterBuffer().vkBuffer(),
                    1, &region);
                Lu::ML::BarrierPlanner::recordComputeBarrier(cmd);
                needWeightsSync = false;
            }

            Lu::ML::ExecutionContext ctx{};
            ctx.activeBatchSize = 1u;
            ctx.maxBatchSize = 1u;
            ctx.isTraining = false;
            ctx.frameIndex = frameIndex;
            evalPoint->recordExecute(cmd, ctx);

            Lu::ML::BarrierPlanner::recordComputeBarrier(cmd);

            if (evalConv1ActId != Lu::ML::kInvalidTensorId) {
                dispatchVis(cmd, 2, evalConv1Img,
                    evalPoint->resolveTensorView(evalConv1ActId, 1u).deviceAddress,
                    6, 28, 28, 3, 2, 2, /*Viridis*/ 0u, 0.55f, 0.5f);
            }

            const uint32_t nc = glyphGen->numClasses();
            evalTicketSolution[frameIndex] = currentEvalSample.glyphChar;
            evalTicketNumClasses[frameIndex] = nc;
            evalProbTickets[frameIndex] = readback.recordReadback(
                cmd, frameIndex,
                *evalPoint->bufferTensor(evalDesc.probsOutputId),
                0, nc * sizeof(float), ++seqCounter);
        }
    }

    void shutdown() {
        if (!initialized) return;
        evalPoint.reset();
        evalSpace.reset();
        trainer.reset();
        batchPreviewImg = {};
        evalGlyphImg = {};
        evalConv1Img = {};
        staging = {};
        readback = {};
        if (visPipe != VK_NULL_HANDLE) { vkDestroyPipeline(Lu::Core::vkDevice, visPipe, nullptr); visPipe = VK_NULL_HANDLE; }
        if (visLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(Lu::Core::vkDevice, visLayout, nullptr); visLayout = VK_NULL_HANDLE; }
        if (visPool != VK_NULL_HANDLE) { vkDestroyDescriptorPool(Lu::Core::vkDevice, visPool, nullptr); visPool = VK_NULL_HANDLE; }
        if (visDsl != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(Lu::Core::vkDevice, visDsl, nullptr); visDsl = VK_NULL_HANDLE; }
        initialized = false;
    }
};

// =============================================================================
// Persistent ECS State & Dual-Level Switching Helpers
// =============================================================================
struct Bootstrap {
    inline static std::shared_ptr<SharedState> shared{};
};

struct PersistentStudioState {
    std::shared_ptr<SharedState> shared{};
    flecs::entity batchPreviewTex{};
    flecs::entity evalGlyphTex{};
    flecs::entity evalConv1Tex{};

    // Smoke-test state machine
    bool smokeReached95{false};
    bool smokeRanBenchmark{false};
    bool smokeReturnedToOpt{false};
};

static void switchToEvalLevel(flecs::world& world);
static void switchToOptimizationLevel(flecs::world& world);

// =============================================================================
// Level A: Optimization Level — Live GPU Training Dashboard
// =============================================================================
struct OptLevelRuntime {
    flecs::entity deviceLabel{};
    flecs::entity statsLabel{};
    flecs::entity btnPlay{};
    flecs::entity btnDataset{};
    flecs::entity btnOpt{};
    flecs::entity btnPrec{};
    flecs::entity btnSpeed{};
    flecs::entity valBar{};
};

class TrainingDashboardLevelModule {
public:
    explicit TrainingDashboardLevelModule(flecs::world& world) {
        world.module<TrainingDashboardLevelModule>();
        world.component<OptLevelRuntime>();

        auto* pst = world.try_get_mut<PersistentStudioState>();
        auto sh = pst->shared;
        sh->inEvalLevel.store(false);

        Lu::LevelScope scope(world, "OptLevel");
        auto& rt = world.ensure<OptLevelRuntime>();

        auto root = world.entity("OptRoot")
            .child_of(scope.root())
            .set<Lu::Component::Transform2D>({.position = {20.f, 18.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1240.f, 704.f},
                .glass = true,
                .title = "Lu::ML Section 5 — Optimization Level: Live LeNet-5 GPU Training Dashboard"
            });

        rt.deviceLabel = world.entity("OptDeviceLbl")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {20.f, 44.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Initializing Vulkan 1.3 + FreeType Procedural Glyph Generator...",
                .fontSize = 13.f,
                .color = Lu::UI::srgb(0.60f, 0.80f, 0.98f, 1.f),
                .maxWidth = 1180.f
            });

        // Left: Live 4x4 mini-batch preview ImageTensor
        world.entity("OptBatchTitle").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {20.f, 76.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Live Procedural Mini-Batch Preview (16 x 32x32, FreeType + Augmentations)",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.86f, 0.92f, 1.f, 1.f),
                .maxWidth = 520.f
            });

        Lu::Component::UISurface imgSurf{};
        imgSurf.fill = {1.f, 1.f, 1.f, 1.f};
        imgSurf.border = Lu::UI::srgb(0.28f, 0.78f, 0.98f, 1.f);
        imgSurf.borderWidth = 2.0f;
        imgSurf.cornerRadius = 8.f;

        world.entity("OptBatchImg").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {20.f, 102.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {480.f, 480.f},
                .useThemeSurface = false,
                .surface = imgSurf,
                .texture = pst->batchPreviewTex
            });

        // Playback controls under mini-batch preview
        rt.btnPlay = world.entity("OptBtnPlay").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {20.f, 602.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = sh->playing.load() ? "Pause [Space]" : "Train [Space]",
                .size = {140.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->playing.store(!sh->playing.load()); }
            });

        world.entity("OptBtnStep1").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {170.f, 602.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Step +1 [S]",
                .size = {104.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->playing.store(false); sh->pendingManualSteps.fetch_add(1u); }
            });

        world.entity("OptBtnStep10").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {284.f, 602.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Step +10",
                .size = {100.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->playing.store(false); sh->pendingManualSteps.fetch_add(10u); }
            });

        world.entity("OptBtnReset").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {394.f, 602.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Reset [R]",
                .size = {106.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->playing.store(false); sh->resetRequested.store(true); }
            });

        // Right panel: Hyperparameters, Telemetry & Level Transition
        auto right = world.entity("OptRight").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {524.f, 76.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {696.f, 570.f},
                .glass = true,
                .title = "Training Telemetry & Configuration"
            });

        rt.statsLabel = world.entity("OptStatsLbl").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 50.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Step: 0 (Paused) | Loss: --- | Train Acc: --- | Val Acc: ---",
                .fontSize = 17.f,
                .color = Lu::UI::srgb(0.32f, 0.94f, 0.64f, 1.f),
                .maxWidth = 656.f
            });

        rt.valBar = world.entity("OptValBar").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 102.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIProgressBar{
                .value = 0.0f,
                .size = {656.f, 36.f},
                .label = "Held-Out Validation Accuracy"
            });

        rt.btnDataset = world.entity("OptBtnDataset").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 168.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = sh->datasetMode.load() == 0u ? "Dataset: Digits 0-9 (10 cls)" : "Dataset: Letters A-Z (26 cls)",
                .size = {318.f, 44.f},
                .onClicked = [sh](flecs::entity) {
                    sh->playing.store(false);
                    sh->datasetMode.store((sh->datasetMode.load() + 1u) % 2u);
                    sh->rebuildRequested.store(true);
                }
            });

        rt.btnOpt = world.entity("OptBtnOptimizer").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {358.f, 168.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = sh->optimizerIdx.load() == 0u ? "Optimizer: AdamW" : "Optimizer: SGD + Mom",
                .size = {318.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->optimizerIdx.store((sh->optimizerIdx.load() + 1u) % 2u); }
            });

        rt.btnPrec = world.entity("OptBtnPrecision").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 228.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = sh->precisionIdx.load() == 0u ? "GEMM: FP32 Tiled" : "GEMM: CoopMat FP16->32",
                .size = {318.f, 44.f},
                .onClicked = [sh](flecs::entity) {
                    sh->playing.store(false);
                    sh->precisionIdx.store((sh->precisionIdx.load() + 1u) % 2u);
                    sh->rebuildRequested.store(true);
                }
            });

        rt.btnSpeed = world.entity("OptBtnSpeed").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {358.f, 228.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Speed: Fast (160/s)",
                .size = {318.f, 44.f},
                .onClicked = [sh](flecs::entity) { sh->speedIdx.store((sh->speedIdx.load() + 1u) % 4u); }
            });

        // Big Level Transition Button -> Evaluation Level
        world.entity("OptBtnToEval").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 320.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Switch to Visual Evaluation Level [Tab]",
                .size = {656.f, 56.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    switchToEvalLevel(w);
                }
            });

        world.entity("OptHelp").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {20.f, 404.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Workflow:\n"
                        "  1. Click [Train] (or press Space) to train LeNet-5 live on procedural FreeType glyphs.\n"
                        "  2. Watch Held-Out Validation Accuracy climb above 95% within seconds.\n"
                        "  3. Click [Switch to Visual Evaluation Level] (or Tab) to test individual glyphs with\n"
                        "     live SDF Solution/Guess readouts and Green/Red correctness feedback!",
                .fontSize = 13.f,
                .color = Lu::UI::srgb(0.74f, 0.80f, 0.90f, 1.f),
                .maxWidth = 656.f
            });

        world.system("OptLevelTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* pst = w.try_get_mut<PersistentStudioState>();
                auto* rt = w.try_get_mut<OptLevelRuntime>();
                if (!pst || !rt || !pst->shared) return;
                auto& sh = *pst->shared;

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) sh.playing.store(!sh.playing.load());
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyS)) { sh.playing.store(false); sh.pendingManualSteps.fetch_add(1u); }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyR)) { sh.playing.store(false); sh.resetRequested.store(true); }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) { switchToEvalLevel(w); return; }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) { Lu::Core::isRunning.store(false, std::memory_order_relaxed); return; }
                }

                std::string dev;
                uint64_t step = 0, params = 0;
                float loss = 0.f, tAcc = 0.f, vAcc = 0.f, sps = 0.f;
                {
                    std::lock_guard<std::mutex> lk(sh.mutex);
                    dev = sh.deviceLine;
                    step = sh.stepCount;
                    params = sh.totalParams;
                    loss = sh.trainLoss;
                    tAcc = sh.trainAcc;
                    vAcc = sh.valAcc;
                    sps = sh.samplesPerSec;
                }

                if (!dev.empty() && rt->deviceLabel.is_alive()) {
                    if (auto* l = rt->deviceLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != dev) { l->text = dev; rt->deviceLabel.modified<Lu::Component::UILabel>(); }
                    }
                }
                if (rt->statsLabel.is_alive()) {
                    char buf[256];
                    std::snprintf(buf, sizeof(buf),
                        "Step: %llu (%s) | Loss: %.4f | Train: %.1f%% | Val: %.1f%% | %.0f samples/s | %llu params",
                        static_cast<unsigned long long>(step),
                        sh.playing.load() ? "Training" : "Paused",
                        loss, tAcc * 100.f, vAcc * 100.f, sps,
                        static_cast<unsigned long long>(params));
                    if (auto* l = rt->statsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != buf) { l->text = buf; rt->statsLabel.modified<Lu::Component::UILabel>(); }
                    }
                }
                if (rt->valBar.is_alive()) {
                    if (auto* bar = rt->valBar.try_get_mut<Lu::Component::UIProgressBar>()) {
                        bar->value = vAcc;
                        rt->valBar.modified<Lu::Component::UIProgressBar>();
                    }
                }

                // Sync button captions
                auto syncBtn = [](flecs::entity e, const char* txt) {
                    if (!e.is_alive()) return;
                    if (auto* b = e.try_get_mut<Lu::Component::UIButton>()) {
                        if (b->text != txt) { b->text = txt; e.modified<Lu::Component::UIButton>(); }
                    }
                };
                syncBtn(rt->btnPlay, sh.playing.load() ? "Pause [Space]" : "Train [Space]");
                syncBtn(rt->btnDataset, sh.datasetMode.load() == 0u ? "Dataset: Digits 0-9 (10 cls)" : "Dataset: Letters A-Z (26 cls)");
                syncBtn(rt->btnOpt, sh.optimizerIdx.load() == 0u ? "Optimizer: AdamW" : "Optimizer: SGD + Mom");
                syncBtn(rt->btnPrec, sh.precisionIdx.load() == 0u ? "GEMM: FP32 Tiled" : "GEMM: CoopMat FP16->32");
                static const char* kSpeedLabels[4] = {"Speed: Slow (10/s)", "Speed: Med (40/s)", "Speed: Fast (160/s)", "Speed: Turbo (Max)"};
                syncBtn(rt->btnSpeed, kSpeedLabels[sh.speedIdx.load() % 4u]);

                // Smoke-test state machine
                if (sh.smokeMode.load()) {
                    if (pst->smokeReturnedToOpt) {
                        std::cout << "[SmokeTest PASS] LeNet-5 converged to >95%, passed 100-sample eval benchmark, and completed Opt <-> Eval round-trip!\n";
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                        return;
                    }
                    if (!pst->smokeReached95 && step >= 260 && vAcc >= 0.96f) {
                        pst->smokeReached95 = true;
                        sh.playing.store(false);
                        std::cout << "[SmokeTest] Training converged at step=" << step
                                  << " valAcc=" << (vAcc * 100.f) << "% -> Switching to Evaluation Level...\n";
                        switchToEvalLevel(w);
                    }
                }
            });
    }
};

// =============================================================================
// Level B: Evaluation / Testing Level — Interactive Visual Glyph Control UI
// =============================================================================
struct EvalLevelRuntime {
    flecs::entity glyphFrame{};
    flecs::entity statusBanner{};
    flecs::entity solutionLabel{};
    flecs::entity guessLabel{};
    std::array<flecs::entity, 3> top3Bars{};
    flecs::entity benchLabel{};
    uint64_t lastSeenEvalSeq{0};
    float flashTimer{0.0f};
    bool flashCorrect{true};
    bool smokeExecFired{false};
    bool smokeBenchFired{false};
};

class GlyphTestLevelModule {
public:
    explicit GlyphTestLevelModule(flecs::world& world) {
        world.module<GlyphTestLevelModule>();
        world.component<EvalLevelRuntime>();

        auto* pst = world.try_get_mut<PersistentStudioState>();
        auto sh = pst->shared;
        sh->playing.store(false);
        sh->inEvalLevel.store(true);
        sh->genNewGlyphRequested.store(true);

        Lu::LevelScope scope(world, "EvalLevel");
        auto& rt = world.ensure<EvalLevelRuntime>();
        rt.flashTimer = 0.0f;
        rt.smokeExecFired = false;
        rt.smokeBenchFired = false;
        {
            std::lock_guard<std::mutex> lk(sh->mutex);
            rt.lastSeenEvalSeq = sh->evalResultSeq;
        }

        auto root = world.entity("EvalRoot")
            .child_of(scope.root())
            .set<Lu::Component::Transform2D>({.position = {20.f, 18.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1240.f, 704.f},
                .glass = true,
                .title = "Lu::ML Section 5 — Evaluation Level: Interactive LeNet-5 Visual Glyph Inspector"
            });

        // Left: Large Framed Glyph Viewport (border turns bright Green / Red on Execute!)
        world.entity("EvalGlyphHdr").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {28.f, 54.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Generated Procedural Glyph (32x32 ImageTensor)",
                .fontSize = 15.f,
                .color = Lu::UI::srgb(0.86f, 0.92f, 1.f, 1.f),
                .maxWidth = 340.f
            });

        Lu::Component::UISurface glyphSurf{};
        glyphSurf.fill = {1.f, 1.f, 1.f, 1.f};
        glyphSurf.border = Lu::UI::srgb(0.32f, 0.72f, 0.96f, 1.f);
        glyphSurf.borderWidth = 4.0f;
        glyphSurf.cornerRadius = 10.f;

        rt.glyphFrame = world.entity("EvalGlyphPanel").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {28.f, 82.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {320.f, 320.f},
                .useThemeSurface = false,
                .surface = glyphSurf,
                .texture = pst->evalGlyphTex
            });

        // Live Conv1 feature-map strip beneath the glyph
        world.entity("EvalConv1Hdr").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {28.f, 418.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Live Conv1 Activations (6 x 28x28)",
                .fontSize = 13.f,
                .color = Lu::UI::srgb(0.75f, 0.85f, 0.96f, 1.f),
                .maxWidth = 320.f
            });

        Lu::Component::UISurface c1Surf{};
        c1Surf.fill = {1.f, 1.f, 1.f, 1.f};
        c1Surf.border = Lu::UI::srgb(0.28f, 0.56f, 0.80f, 1.f);
        c1Surf.borderWidth = 1.5f;
        c1Surf.cornerRadius = 6.f;

        world.entity("EvalConv1Panel").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {28.f, 440.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {320.f, 212.f},
                .useThemeSurface = false,
                .surface = c1Surf,
                .texture = pst->evalConv1Tex
            });

        // Right Panel: SDF Solution & Guess Readouts, Green/Red Banner, Top-3 Bars & Controls
        auto right = world.entity("EvalRight").child_of(root)
            .set<Lu::Component::Transform2D>({.position = {380.f, 64.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {836.f, 608.f},
                .glass = true,
                .title = "Inference Result & Correctness Feedback"
            });

        rt.statusBanner = world.entity("EvalStatusBanner").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {24.f, 52.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "READY — Press [Execute] to classify this glyph on GPU",
                .fontSize = 22.f,
                .color = Lu::UI::srgb(0.85f, 0.90f, 0.98f, 1.f),
                .maxWidth = 788.f
            });

        rt.solutionLabel = world.entity("EvalSolutionLbl").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {24.f, 102.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Solution: ?",
                .fontSize = 36.f,
                .color = Lu::UI::srgb(0.95f, 0.97f, 1.0f, 1.f),
                .maxWidth = 360.f
            });

        rt.guessLabel = world.entity("EvalGuessLbl").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {410.f, 102.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Guess: ?",
                .fontSize = 36.f,
                .color = Lu::UI::srgb(0.65f, 0.72f, 0.84f, 1.f),
                .maxWidth = 380.f
            });

        // Top-3 Softmax probability bars
        for (size_t i = 0; i < 3; ++i) {
            rt.top3Bars[i] = world.entity(("EvalTop3_" + std::to_string(i)).c_str()).child_of(right)
                .set<Lu::Component::Transform2D>({.position = {24.f, 178.f + static_cast<float>(i) * 48.f}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIProgressBar{
                    .value = 0.0f,
                    .size = {788.f, 34.f},
                    .label = "Top-" + std::to_string(i + 1) + " Class"
                });
        }

        // Primary Controls: Generate New Image, Execute, 100-Sample Benchmark
        world.entity("EvalBtnNew").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {24.f, 344.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Generate New Image [N]",
                .size = {252.f, 52.f},
                .onClicked = [sh](flecs::entity) { sh->genNewGlyphRequested.store(true); }
            });

        world.entity("EvalBtnExecute").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {292.f, 344.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Execute [Enter]",
                .size = {252.f, 52.f},
                .onClicked = [sh](flecs::entity) { sh->executeEvalRequested.store(true); }
            });

        world.entity("EvalBtnBench").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {560.f, 344.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "100-Sample Bench [B]",
                .size = {252.f, 52.f},
                .onClicked = [sh](flecs::entity) { sh->benchmarkRequested.store(true); }
            });

        rt.benchLabel = world.entity("EvalBenchLbl").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {24.f, 416.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Click [100-Sample Bench] to measure held-out accuracy",
                .fontSize = 15.f,
                .color = Lu::UI::srgb(0.95f, 0.88f, 0.55f, 1.f),
                .maxWidth = 788.f
            });

        // Return to Optimization Level Button
        world.entity("EvalBtnBack").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {24.f, 514.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Return to Optimization Level [Tab]",
                .size = {788.f, 56.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    switchToOptimizationLevel(w);
                }
            });

        world.system("EvalLevelTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* pst = w.try_get_mut<PersistentStudioState>();
                auto* rt = w.try_get_mut<EvalLevelRuntime>();
                if (!pst || !rt || !pst->shared) return;
                auto& sh = *pst->shared;

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyN)) sh.genNewGlyphRequested.store(true);
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEnter) ||
                        input->wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) {
                        sh.executeEvalRequested.store(true);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyB)) sh.benchmarkRequested.store(true);
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) { switchToOptimizationLevel(w); return; }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) { Lu::Core::isRunning.store(false, std::memory_order_relaxed); return; }
                }

                bool hasRes = false, correct = false;
                char sol = '?', guess = '?';
                uint64_t evalSeq = 0;
                std::array<Top3Entry, 3> top3{};
                std::string benchStr;
                float benchAcc = -1.f;
                {
                    std::lock_guard<std::mutex> lk(sh.mutex);
                    hasRes = sh.hasEvalResult;
                    sol = sh.solutionChar;
                    guess = sh.guessChar;
                    correct = sh.lastCorrect;
                    evalSeq = sh.evalResultSeq;
                    top3 = sh.top3;
                    benchStr = sh.benchmarkSummary;
                    benchAcc = sh.lastBenchmarkAcc;
                }

                // Trigger smooth Green / Red visual flash whenever a new Execute result arrives
                if (evalSeq != rt->lastSeenEvalSeq) {
                    rt->lastSeenEvalSeq = evalSeq;
                    rt->flashTimer = 1.0f;
                    rt->flashCorrect = correct;
                }
                if (rt->flashTimer > 0.0f) {
                    rt->flashTimer = std::max(0.0f, rt->flashTimer - std::min(w.delta_time(), 0.05f) * 1.4f);
                }

                // Update Solution & Guess SDF Labels
                if (rt->solutionLabel.is_alive()) {
                    const std::string sTxt = std::string("Solution: ") + sol;
                    if (auto* l = rt->solutionLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != sTxt) { l->text = sTxt; rt->solutionLabel.modified<Lu::Component::UILabel>(); }
                    }
                }
                if (rt->guessLabel.is_alive()) {
                    const std::string gTxt = std::string("Guess: ") + (hasRes ? guess : '?');
                    const glm::vec4 gCol = !hasRes
                        ? Lu::UI::srgb(0.65f, 0.72f, 0.84f, 1.f)
                        : (correct ? Lu::UI::srgb(0.18f, 0.96f, 0.45f, 1.f) : Lu::UI::srgb(0.98f, 0.24f, 0.28f, 1.f));
                    if (auto* l = rt->guessLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != gTxt || l->color != gCol) {
                            l->text = gTxt;
                            l->color = gCol;
                            rt->guessLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }

                // Update Green / Red Status Banner & Glyph Frame Border Pulse
                if (rt->statusBanner.is_alive()) {
                    const std::string bTxt = !hasRes
                        ? "READY — Press [Execute] to classify this glyph on GPU"
                        : (correct ? "CORRECT!  Model prediction matches ground truth"
                                   : "INCORRECT — Prediction did not match ground truth");
                    const glm::vec4 bCol = !hasRes
                        ? Lu::UI::srgb(0.85f, 0.90f, 0.98f, 1.f)
                        : (correct ? Lu::UI::srgb(0.18f, 0.96f, 0.45f, 1.f) : Lu::UI::srgb(0.98f, 0.26f, 0.30f, 1.f));
                    if (auto* l = rt->statusBanner.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != bTxt || l->color != bCol) {
                            l->text = bTxt;
                            l->color = bCol;
                            rt->statusBanner.modified<Lu::Component::UILabel>();
                        }
                    }
                }

                if (rt->glyphFrame.is_alive()) {
                    if (auto* p = rt->glyphFrame.try_get_mut<Lu::Component::UIPanel>()) {
                        glm::vec4 targetBorder = Lu::UI::srgb(0.32f, 0.72f, 0.96f, 1.f);
                        float borderW = 4.0f;
                        if (hasRes) {
                            targetBorder = correct
                                ? Lu::UI::srgb(0.16f, 0.96f, 0.44f, 1.f)
                                : Lu::UI::srgb(0.98f, 0.22f, 0.26f, 1.f);
                            borderW = 5.0f + 7.0f * rt->flashTimer; // Smooth pulse effect on Execute!
                        }
                        if (p->surface.border != targetBorder || std::fabs(p->surface.borderWidth - borderW) > 0.05f) {
                            p->surface.border = targetBorder;
                            p->surface.borderWidth = borderW;
                            rt->glyphFrame.modified<Lu::Component::UIPanel>();
                        }
                    }
                }

                // Top-3 Softmax confidence bars
                for (size_t i = 0; i < 3; ++i) {
                    if (!rt->top3Bars[i].is_alive()) continue;
                    char lbl[64];
                    if (hasRes) {
                        std::snprintf(lbl, sizeof(lbl), "Rank #%zu:  '%c'   (%.1f%%)", i + 1, top3[i].ch, top3[i].prob * 100.f);
                    } else {
                        std::snprintf(lbl, sizeof(lbl), "Rank #%zu:  ---", i + 1);
                    }
                    if (auto* bar = rt->top3Bars[i].try_get_mut<Lu::Component::UIProgressBar>()) {
                        bar->value = hasRes ? top3[i].prob : 0.0f;
                        bar->label = lbl;
                        rt->top3Bars[i].modified<Lu::Component::UIProgressBar>();
                    }
                }

                if (rt->benchLabel.is_alive()) {
                    if (auto* l = rt->benchLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != benchStr) { l->text = benchStr; rt->benchLabel.modified<Lu::Component::UILabel>(); }
                    }
                }

                // Smoke-test: execute 1 single glyph, run 100-sample benchmark, verify >= 95%, switch back!
                if (sh.smokeMode.load()) {
                    if (!rt->smokeExecFired) {
                        rt->smokeExecFired = true;
                        sh.executeEvalRequested.store(true);
                    } else if (hasRes && !rt->smokeBenchFired) {
                        rt->smokeBenchFired = true;
                        sh.benchmarkRequested.store(true);
                    } else if (rt->smokeBenchFired && benchAcc >= 0.0f) {
                        if (benchAcc >= 0.95f) {
                            pst->smokeReturnedToOpt = true;
                            switchToOptimizationLevel(w);
                        } else {
                            std::cerr << "[SmokeTest FAIL] 100-sample benchmark accuracy below 95%: "
                                      << (benchAcc * 100.f) << "%\n";
                            Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                        }
                    }
                }
            });
    }
};

static void switchToEvalLevel(flecs::world& world) {
    Lu::RequestLevelTransition(world, [](flecs::world& w) {
        Lu::LevelScope::destroy(w, "OptLevel");
        Lu::UnloadModuleScope(w, "MLSec5Demo::TrainingDashboardLevelModule");
        w.import<GlyphTestLevelModule>();
    });
}

static void switchToOptimizationLevel(flecs::world& world) {
    Lu::RequestLevelTransition(world, [](flecs::world& w) {
        Lu::LevelScope::destroy(w, "EvalLevel");
        Lu::UnloadModuleScope(w, "MLSec5Demo::GlyphTestLevelModule");
        w.import<TrainingDashboardLevelModule>();
    });
}

struct Section5BootstrapModule {
    explicit Section5BootstrapModule(flecs::world& world) {
        auto& pst = world.ensure<PersistentStudioState>();
        pst.shared = Bootstrap::shared;

        // Persistent texture entities (NOT parented to LevelScope -> zero leaks across transitions!)
        pst.batchPreviewTex = world.entity("ML::Sec5BatchPreviewTex");
        pst.evalGlyphTex    = world.entity("ML::Sec5EvalGlyphTex");
        pst.evalConv1Tex    = world.entity("ML::Sec5EvalConv1Tex");
        if (pst.shared) {
            pst.shared->batchPreviewTexEnt.store(pst.batchPreviewTex.id(), std::memory_order_release);
            pst.shared->evalGlyphTexEnt.store(pst.evalGlyphTex.id(), std::memory_order_release);
            pst.shared->evalConv1TexEnt.store(pst.evalConv1Tex.id(), std::memory_order_release);
        }

        world.import<TrainingDashboardLevelModule>();
    }
};

} // namespace MLSec5Demo

int main(int argc, char** argv) {
    auto shared = std::make_shared<MLSec5Demo::SharedState>();
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke") {
            shared->smokeMode.store(true);
            shared->playing.store(true);
            shared->speedIdx.store(3u); // Turbo for fast automated convergence verification
        }
    }

    auto gpu = std::make_shared<MLSec5Demo::StudioGpuState>();
    MLSec5Demo::Bootstrap::shared = shared;

    Lu::App("LuEngine — ML Section 5: Dual-Level LeNet-5 Glyph Training & Evaluation Studio", false, 1280, 740)
        .useDefaultUI(MLSec5Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
        .setGamePreRenderComputeHook(
            [gpu, shared](uint32_t frameIndex, const Lu::Core::Command& cmd,
                          Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty) {
                gpu->recordFrame(frameIndex, cmd, textures, markDescriptorsDirty, *shared);
            },
            [gpu]() {
                gpu->shutdown();
            })
        .importModule<MLSec5Demo::Section5BootstrapModule>()
        .run();

    MLSec5Demo::Bootstrap::shared.reset();
    return 0;
}
