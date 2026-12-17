#include "App.hpp"
#include "MLAdjoint.hpp"
#include "MLConvOps.hpp"
#include "MLDeviceCapabilities.hpp"
#include "MLLeNet.hpp"
#include "Shader.hpp"

#include "UIButton.hpp"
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
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace MLSec4Demo {

static constexpr uint32_t kImgSize = 32;
static constexpr uint32_t kNumClasses = 10;

static std::string findUiFont() {
    for (const char* p : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "C:/Windows/Fonts/consola.ttf"}) {
        if (std::filesystem::exists(p)) return p;
    }
    return "";
}

enum class PatternKind : uint32_t {
    Digit3 = 0,
    Digit8 = 1,
    LetterA = 2,
    Ring = 3
};

// Generates a crisp 32x32 synthetic glyph/pattern normalized to [-1, 1].
static std::vector<float> generatePattern(PatternKind kind) {
    std::vector<float> img(kImgSize * kImgSize, -0.9f);
    auto setStroke = [&](float px, float py, float val) {
        for (uint32_t y = 0; y < kImgSize; ++y) {
            for (uint32_t x = 0; x < kImgSize; ++x) {
                const float dx = static_cast<float>(x) - px;
                const float dy = static_cast<float>(y) - py;
                const float d2 = dx * dx + dy * dy;
                const float g = std::exp(-d2 / 2.2f);
                float& dst = img[y * kImgSize + x];
                dst = std::max(dst, -0.9f + val * 1.9f * g);
            }
        }
    };
    auto drawSeg = [&](float x0, float y0, float x1, float y1) {
        for (int i = 0; i <= 24; ++i) {
            const float t = static_cast<float>(i) / 24.0f;
            setStroke(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, 1.0f);
        }
    };
    auto drawArc = [&](float cx, float cy, float rx, float ry, float a0, float a1) {
        for (int i = 0; i <= 36; ++i) {
            const float t = static_cast<float>(i) / 36.0f;
            const float a = a0 + (a1 - a0) * t;
            setStroke(cx + rx * std::cos(a), cy + ry * std::sin(a), 1.0f);
        }
    };

    constexpr float kPi = 3.14159265f;
    if (kind == PatternKind::Digit3) {
        drawArc(15.5f, 10.5f, 6.0f, 4.8f, -kPi * 0.85f, kPi * 0.48f);
        drawArc(15.5f, 21.0f, 6.5f, 5.2f, -kPi * 0.48f, kPi * 0.85f);
    } else if (kind == PatternKind::Digit8) {
        drawArc(16.0f, 10.5f, 5.5f, 4.8f, 0.0f, 2.0f * kPi);
        drawArc(16.0f, 21.0f, 6.5f, 5.4f, 0.0f, 2.0f * kPi);
    } else if (kind == PatternKind::LetterA) {
        drawSeg(16.0f, 5.0f, 8.0f, 26.0f);
        drawSeg(16.0f, 5.0f, 24.0f, 26.0f);
        drawSeg(11.0f, 18.5f, 21.0f, 18.5f);
    } else {
        drawArc(16.0f, 16.0f, 10.0f, 10.0f, 0.0f, 2.0f * kPi);
        drawSeg(7.0f, 16.0f, 25.0f, 16.0f);
        drawSeg(16.0f, 7.0f, 16.0f, 25.0f);
    }
    return img;
}

struct SharedState {
    std::mutex mutex;
    float loss{0.0f};
    uint32_t predictedClass{0};
    float topProb{0.0f};
    uint64_t totalParams{0};
    std::string deviceLine{};
    std::string gradCheckSummary{"Click [Run 4-Suite Frechet Check] or press [G] to validate full LeNet-5"};

    std::atomic<uint32_t> patternIdx{0};
    std::atomic<uint32_t> poolIdx{0};       // 0=AvgPool, 1=Subsample, 2=MaxPool
    std::atomic<uint32_t> precisionIdx{0};  // 0=FP32 Tiled, 1=CoopMat FP16->FP32
    std::atomic<uint32_t> targetClass{3};
    std::atomic<bool> useBatchNorm{false};
    std::atomic<bool> rebuildRequested{false};
    std::atomic<bool> reseedRequested{false};
    std::atomic<bool> rerunRequested{true};
    std::atomic<bool> gradCheckRequested{false};
    std::atomic<bool> gradCheckDone{false};
    std::atomic<bool> smokeMode{false};

    std::atomic<flecs::entity_t> inputTexEnt{0};
    std::atomic<flecs::entity_t> conv1TexEnt{0};
    std::atomic<flecs::entity_t> conv2TexEnt{0};
    std::atomic<flecs::entity_t> sensTexEnt{0};
};

// Runs the comprehensive Section 4 Fréchet adjoint verification suite on GPU.
static Lu::ML::FrechetGradCheckResult runFullCnnGradCheck(bool verbose) {
    // 1. Full LeNet-5 (AvgPool + Tanh)
    auto lenet5Avg = Lu::ML::LeNetBuilder::buildLeNet5(kNumClasses, 32, true, Lu::ML::GemmPrecision::FP32Tiled);
    auto r1 = Lu::ML::VerifyFrechetAdjoint(lenet5Avg, Lu::ML::LossKind::SoftmaxCrossEntropy, 4u, 20u, 5e-3f, 5e-3f, 101u);
    if (verbose) std::cout << "[Sec4 Check 1/4 LeNet-5 AvgPool]   " << r1.summary << "\n";

    // 2. Full LeNet-5 (Bell Labs Trainable Subsample2D + Tanh)
    Lu::ML::LeNet5Config subCfg{};
    subCfg.name = "LeNet5_Subsample";
    subCfg.poolKind = Lu::ML::LeNetPoolKind::Subsample;
    auto lenet5Sub = Lu::ML::LeNetBuilder::buildLeNet5(subCfg);
    auto r2 = Lu::ML::VerifyFrechetAdjoint(lenet5Sub, Lu::ML::LossKind::SoftmaxCrossEntropy, 4u, 20u, 5e-3f, 5e-3f, 202u);
    if (verbose) std::cout << "[Sec4 Check 2/4 LeNet-5 Subsample] " << r2.summary << "\n";

    // 3. LeNet-1 (MaxPool2D + Tanh, smaller eps=2e-3f to avoid straddling MaxPool argmax ties)
    auto lenet1Max = Lu::ML::LeNetBuilder::buildLeNet1(kNumClasses, 28, true, Lu::ML::LeNetPoolKind::MaxPool);
    auto r3 = Lu::ML::VerifyFrechetAdjoint(lenet1Max, Lu::ML::LossKind::SoftmaxCrossEntropy, 4u, 20u, 2e-3f, 5e-3f, 303u);
    if (verbose) std::cout << "[Sec4 Check 3/4 LeNet-1 MaxPool]   " << r3.summary << "\n";

    // 4. LeNet-5 with BatchNorm2D
    Lu::ML::LeNet5Config bnCfg{};
    bnCfg.name = "LeNet5_BatchNorm";
    bnCfg.useBatchNorm = true;
    auto lenet5Bn = Lu::ML::LeNetBuilder::buildLeNet5(bnCfg);
    auto r4 = Lu::ML::VerifyFrechetAdjoint(lenet5Bn, Lu::ML::LossKind::SoftmaxCrossEntropy, 4u, 20u, 5e-3f, 5e-3f, 404u);
    if (verbose) std::cout << "[Sec4 Check 4/4 LeNet-5 BatchNorm] " << r4.summary << "\n";

    Lu::ML::FrechetGradCheckResult combined{};
    combined.passed = r1.passed && r2.passed && r3.passed && r4.passed;
    combined.checkedCoords = r1.checkedCoords + r2.checkedCoords + r3.checkedCoords + r4.checkedCoords;
    combined.maxRelError = std::max({r1.maxRelError, r2.maxRelError, r3.maxRelError, r4.maxRelError});
    combined.maxAbsError = std::max({r1.maxAbsError, r2.maxAbsError, r3.maxAbsError, r4.maxAbsError});
    combined.baselineLoss = r1.baselineLoss;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "4/4 CNN Suites [%s] | Avg=%.1e Sub=%.1e Max=%.1e BN=%.1e",
        combined.passed ? "PASS" : "FAIL",
        r1.maxRelError, r2.maxRelError, r3.maxRelError, r4.maxRelError);
    combined.summary = buf;
    return combined;
}

struct InspectorGpuState {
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
    uint32_t seedCounter{1337u};
    uint64_t seqCounter{0};

    Lu::ML::MLDeviceCapabilities caps{};
    Lu::ML::StagingRing staging{};
    Lu::ML::ReadbackRing readback{};

    Lu::ML::ComputationalGraphArchitecture fwdArch{};
    Lu::ML::TrainingGraphDesc trainDesc{};
    std::shared_ptr<Lu::ML::FunctionSpace> trainSpace{};
    std::unique_ptr<Lu::ML::FunctionPoint> trainPoint{};

    Lu::ML::TensorId conv1ActId{Lu::ML::kInvalidTensorId};
    Lu::ML::TensorId conv2ActId{Lu::ML::kInvalidTensorId};

    // 4 zero-copy RGBA8 ImageTensors displayed directly in LuEngine UI!
    Lu::ML::ImageTensor inputImg{}; // 32x32
    Lu::ML::ImageTensor conv1Img{}; // 3x2 grid of 28x28 (pad 2) = 88x58
    Lu::ML::ImageTensor conv2Img{}; // 4x4 grid of 10x10 (pad 2) = 46x46
    Lu::ML::ImageTensor sensImg{};  // 32x32 |dJ/dx|

    VkDescriptorSetLayout visDsl{VK_NULL_HANDLE};
    VkDescriptorPool visPool{VK_NULL_HANDLE};
    std::array<VkDescriptorSet, 4> visSets{};
    VkPipelineLayout visLayout{VK_NULL_HANDLE};
    VkPipeline visPipe{VK_NULL_HANDLE};

    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> lossTickets{};
    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> probTickets{};

    bool needParamUpload{true};
    bool needInputUpload{true};
    bool needForwardAdjoint{true};

    void createVisPipeline() {
        VkDescriptorSetLayoutBinding b{};
        b.binding = 0;
        b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

        VkDescriptorSetLayoutCreateInfo dslInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dslInfo.bindingCount = 1;
        dslInfo.pBindings = &b;
        LU_CHECK_VULKAN(vkCreateDescriptorSetLayout(Lu::Core::vkDevice, &dslInfo, nullptr, &visDsl),
                        "MLSec4", "vkCreateDescriptorSetLayout");

        VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VisPC)};
        VkPipelineLayoutCreateInfo plInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts = &visDsl;
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges = &pcRange;
        LU_CHECK_VULKAN(vkCreatePipelineLayout(Lu::Core::vkDevice, &plInfo, nullptr, &visLayout),
                        "MLSec4", "vkCreatePipelineLayout");

        Lu::Core::Shader sh("shader/ml/ml_feature_map_vis.comp.spv");
        VkShaderModule mod = sh.createShaderModule();
        VkComputePipelineCreateInfo pipeInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeInfo.stage.module = mod;
        pipeInfo.stage.pName = "main";
        pipeInfo.layout = visLayout;
        LU_CHECK_VULKAN(vkCreateComputePipelines(Lu::Core::vkDevice, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &visPipe),
                        "MLSec4", "vkCreateComputePipelines");
        vkDestroyShaderModule(Lu::Core::vkDevice, mod, nullptr);

        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 4;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &ps;
        LU_CHECK_VULKAN(vkCreateDescriptorPool(Lu::Core::vkDevice, &poolInfo, nullptr, &visPool),
                        "MLSec4", "vkCreateDescriptorPool");

        std::array<VkDescriptorSetLayout, 4> layouts{visDsl, visDsl, visDsl, visDsl};
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = visPool;
        ai.descriptorSetCount = 4;
        ai.pSetLayouts = layouts.data();
        LU_CHECK_VULKAN(vkAllocateDescriptorSets(Lu::Core::vkDevice, &ai, visSets.data()),
                        "MLSec4", "vkAllocateDescriptorSets");

        std::array<Lu::ML::ImageTensor*, 4> imgs{&inputImg, &conv1Img, &conv2Img, &sensImg};
        for (size_t i = 0; i < 4; ++i) {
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

    void buildModel(SharedState& shared) {
        Lu::ML::LeNet5Config cfg{};
        cfg.name = "LeNet5_Inspector";
        cfg.numClasses = kNumClasses;
        cfg.inputSize = kImgSize;
        cfg.useTanh = true;
        cfg.poolKind = static_cast<Lu::ML::LeNetPoolKind>(shared.poolIdx.load());
        cfg.useBatchNorm = shared.useBatchNorm.load();
        cfg.precision = (shared.precisionIdx.load() == 1u)
            ? Lu::ML::GemmPrecision::CoopMatFP16ToFP32
            : Lu::ML::GemmPrecision::FP32Tiled;

        fwdArch = Lu::ML::LeNetBuilder::buildLeNet5(cfg);
        trainDesc = Lu::ML::AdjointGraphBuilder::buildTrainingGraph(fwdArch, Lu::ML::LossKind::SoftmaxCrossEntropy);

        // Pin conv1_act and conv2_act as outputs so we can visualize them zero-copy after forward!
        conv1ActId = trainDesc.trainArch.findTensorByName("conv1_act_out0");
        conv2ActId = trainDesc.trainArch.findTensorByName("conv2_act_out0");
        if (conv1ActId != Lu::ML::kInvalidTensorId) trainDesc.trainArch.markOutput(conv1ActId);
        if (conv2ActId != Lu::ML::kInvalidTensorId) trainDesc.trainArch.markOutput(conv2ActId);

        trainSpace = Lu::ML::FunctionSpaceFunctor::realize(trainDesc.trainArch);
        trainPoint = std::make_unique<Lu::ML::FunctionPoint>(trainSpace, /*maxBatchSize=*/1u);

        {
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.totalParams = trainSpace->parameterSpace().totalElements;
        }
        needParamUpload = true;
        needInputUpload = true;
        needForwardAdjoint = true;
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

    void init(SharedState& shared) {
        caps = Lu::ML::QueryDeviceCapabilities();
        staging = Lu::ML::StagingRing(4ull * 1024ull * 1024ull);
        readback = Lu::ML::ReadbackRing(256ull * 1024ull);

        inputImg = Lu::ML::ImageTensor::create2D(32, 32, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);
        conv1Img = Lu::ML::ImageTensor::create2D(3 * 28 + 2 * 2, 2 * 28 + 1 * 2, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm); // 88x58
        conv2Img = Lu::ML::ImageTensor::create2D(4 * 10 + 3 * 2, 4 * 10 + 3 * 2, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm); // 46x46
        sensImg  = Lu::ML::ImageTensor::create2D(32, 32, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);

        createVisPipeline();
        buildModel(shared);

        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "GPU: %s | CoopMat KHR(16x16x16): %s | Subgroups: %u | Zero VK_NV_*",
            caps.deviceName.c_str(),
            caps.supportsCooperativeMatrixKHR ? "YES" : "NO",
            caps.subgroupSize);
        {
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.deviceLine = buf;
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

        if (!texturesRegistered) {
            const auto eIn = shared.inputTexEnt.load(std::memory_order_acquire);
            const auto eC1 = shared.conv1TexEnt.load(std::memory_order_acquire);
            const auto eC2 = shared.conv2TexEnt.load(std::memory_order_acquire);
            const auto eSn = shared.sensTexEnt.load(std::memory_order_acquire);
            if (eIn != 0 && eC1 != 0 && eC2 != 0 && eSn != 0) {
                Lu::Core::TextureParameters tp{};
                tp.minFilter = VK_FILTER_NEAREST;
                tp.magFilter = VK_FILTER_NEAREST;
                tp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                tp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                tp.anisotropyEnable = VK_FALSE;

                textures.registerExternalImageView(eIn, inputImg.extent().width, inputImg.extent().height, inputImg.vkFormat(), inputImg.vkImage(), inputImg.vkImageView(), tp);
                textures.registerExternalImageView(eC1, conv1Img.extent().width, conv1Img.extent().height, conv1Img.vkFormat(), conv1Img.vkImage(), conv1Img.vkImageView(), tp);
                textures.registerExternalImageView(eC2, conv2Img.extent().width, conv2Img.extent().height, conv2Img.vkFormat(), conv2Img.vkImage(), conv2Img.vkImageView(), tp);
                textures.registerExternalImageView(eSn, sensImg.extent().width,  sensImg.extent().height,  sensImg.vkFormat(),  sensImg.vkImage(),  sensImg.vkImageView(),  tp);
                texturesRegistered = true;
                markDescriptorsDirty = true;
            }
        }

        if (shared.gradCheckRequested.exchange(false)) {
            vkDeviceWaitIdle(Lu::Core::vkDevice);
            auto res = runFullCnnGradCheck(/*verbose=*/true);
            {
                std::lock_guard<std::mutex> lk(shared.mutex);
                shared.gradCheckSummary = res.summary;
            }
            shared.gradCheckDone.store(true, std::memory_order_release);
        }

        if (shared.rebuildRequested.exchange(false)) {
            vkDeviceWaitIdle(Lu::Core::vkDevice);
            buildModel(shared);
        }

        if (shared.reseedRequested.exchange(false)) {
            seedCounter += 37u;
            needParamUpload = true;
            needForwardAdjoint = true;
        }

        if (shared.rerunRequested.exchange(false)) {
            needInputUpload = true;
            needForwardAdjoint = true;
        }

        if (lossTickets[frameIndex].valid()) {
            float lossVal = 0.0f;
            readback.readTyped<float>(lossTickets[frameIndex], &lossVal, 1);
            std::array<float, kNumClasses> probs{};
            if (probTickets[frameIndex].valid()) {
                readback.readTyped<float>(probTickets[frameIndex], probs.data(), probs.size());
            }
            uint32_t bestC = 0;
            float bestP = probs[0];
            for (uint32_t c = 1; c < kNumClasses; ++c) {
                if (probs[c] > bestP) { bestP = probs[c]; bestC = c; }
            }
            std::lock_guard<std::mutex> lk(shared.mutex);
            shared.loss = lossVal;
            shared.predictedClass = bestC;
            shared.topProb = bestP;
        }

        staging.beginFrame(frameIndex);
        readback.beginFrame(frameIndex);

        if (needParamUpload) {
            auto theta = Lu::ML::InitializeParameters(
                trainSpace->parameterSpace(), Lu::ML::InitKind::XavierUniform, seedCounter);
            staging.uploadToBuffer(
                cmd, frameIndex, theta.data(), theta.size() * sizeof(float),
                trainPoint->parameterBuffer());
            needParamUpload = false;
        }

        if (needInputUpload) {
            const auto pat = generatePattern(static_cast<PatternKind>(shared.patternIdx.load()));
            staging.uploadToBuffer(
                cmd, frameIndex, pat.data(), pat.size() * sizeof(float),
                *trainPoint->bufferTensor(trainDesc.inputId));
            const uint32_t tgt = shared.targetClass.load() % kNumClasses;
            staging.uploadToBuffer(
                cmd, frameIndex, &tgt, sizeof(uint32_t),
                *trainPoint->bufferTensor(trainDesc.targetId));
            needInputUpload = false;
        }

        if (needForwardAdjoint) {
            Lu::ML::ExecutionContext ctx{};
            ctx.activeBatchSize = 1u;
            ctx.maxBatchSize = 1u;
            ctx.isTraining = true;
            ctx.frameIndex = frameIndex;
            trainPoint->recordExecute(cmd, ctx);

            Lu::ML::BarrierPlanner::recordComputeBarrier(cmd);

            dispatchVis(cmd, 0, inputImg,
                trainPoint->resolveTensorView(trainDesc.inputId, 1u).deviceAddress,
                1, 32, 32, 1, 1, 0, /*Grayscale*/ 2u, 0.5f, 0.5f);

            if (conv1ActId != Lu::ML::kInvalidTensorId) {
                dispatchVis(cmd, 1, conv1Img,
                    trainPoint->resolveTensorView(conv1ActId, 1u).deviceAddress,
                    6, 28, 28, 3, 2, 2, /*Viridis*/ 0u, 0.55f, 0.5f);
            }
            if (conv2ActId != Lu::ML::kInvalidTensorId) {
                dispatchVis(cmd, 2, conv2Img,
                    trainPoint->resolveTensorView(conv2ActId, 1u).deviceAddress,
                    16, 10, 10, 4, 4, 2, /*Viridis*/ 0u, 0.75f, 0.5f);
            }
            if (trainDesc.inputGradId != Lu::ML::kInvalidTensorId) {
                dispatchVis(cmd, 3, sensImg,
                    trainPoint->resolveTensorView(trainDesc.inputGradId, 1u).deviceAddress,
                    1, 32, 32, 1, 1, 0, /*|v| Viridis*/ 1u, 18.0f, 0.0f);
            }

            const uint64_t seq = ++seqCounter;
            lossTickets[frameIndex] = readback.recordReadback(
                cmd, frameIndex, *trainPoint->bufferTensor(trainDesc.lossOutputId), 0, sizeof(float), seq);
            probTickets[frameIndex] = readback.recordReadback(
                cmd, frameIndex, *trainPoint->bufferTensor(trainDesc.probsOutputId), 0,
                kNumClasses * sizeof(float), seq);

            needForwardAdjoint = false;
        }
    }

    void shutdown() {
        if (!initialized) return;
        trainPoint.reset();
        trainSpace.reset();
        inputImg = {};
        conv1Img = {};
        conv2Img = {};
        sensImg = {};
        staging = {};
        readback = {};
        if (visPipe != VK_NULL_HANDLE) { vkDestroyPipeline(Lu::Core::vkDevice, visPipe, nullptr); visPipe = VK_NULL_HANDLE; }
        if (visLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(Lu::Core::vkDevice, visLayout, nullptr); visLayout = VK_NULL_HANDLE; }
        if (visPool != VK_NULL_HANDLE) { vkDestroyDescriptorPool(Lu::Core::vkDevice, visPool, nullptr); visPool = VK_NULL_HANDLE; }
        if (visDsl != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(Lu::Core::vkDevice, visDsl, nullptr); visDsl = VK_NULL_HANDLE; }
        initialized = false;
    }
};

struct Bootstrap {
    inline static std::shared_ptr<SharedState> shared{};
};

struct UiState {
    std::shared_ptr<SharedState> shared{};
    flecs::entity inputTex{};
    flecs::entity conv1Tex{};
    flecs::entity conv2Tex{};
    flecs::entity sensTex{};
    flecs::entity deviceLabel{};
    flecs::entity statsLabel{};
    flecs::entity gradLabel{};
    int smokeFrames{0};
    bool smokeGradTriggered{false};
};

class Section4UiModule {
public:
    explicit Section4UiModule(flecs::world& world) {
        world.module<Section4UiModule>();
        world.component<UiState>();

        auto& st = world.ensure<UiState>();
        st.shared = Bootstrap::shared;
        auto sh = st.shared;

        st.inputTex = world.entity("ML::Sec4InputTex");
        st.conv1Tex = world.entity("ML::Sec4Conv1Tex");
        st.conv2Tex = world.entity("ML::Sec4Conv2Tex");
        st.sensTex  = world.entity("ML::Sec4SensTex");
        if (sh) {
            sh->inputTexEnt.store(st.inputTex.id(), std::memory_order_release);
            sh->conv1TexEnt.store(st.conv1Tex.id(), std::memory_order_release);
            sh->conv2TexEnt.store(st.conv2Tex.id(), std::memory_order_release);
            sh->sensTexEnt.store(st.sensTex.id(),   std::memory_order_release);
        }

        auto root = world.entity("Sec4Root")
            .set<Lu::Component::Transform2D>({.position = {20.f, 18.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1240.f, 704.f},
                .glass = true,
                .title = "Lu::ML Section 4 — Bell Labs LeNet-5 Feature-Map & Adjoint Sensitivity Inspector"
            });

        st.deviceLabel = world.entity("Sec4DeviceLbl")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {20.f, 44.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Initializing Vulkan 1.3 ML device...",
                .fontSize = 13.f,
                .color = Lu::UI::srgb(0.60f, 0.80f, 0.98f, 1.f),
                .maxWidth = 1180.f
            });

        Lu::Component::UISurface imgSurf{};
        imgSurf.fill = {1.f, 1.f, 1.f, 1.f};
        imgSurf.border = Lu::UI::srgb(0.28f, 0.72f, 0.94f, 1.f);
        imgSurf.borderWidth = 1.5f;
        imgSurf.cornerRadius = 6.f;

        auto makeCard = [&](const char* name, const char* title, float x, float y, float w, float h, flecs::entity tex) {
            world.entity((std::string(name) + "_Lbl").c_str())
                .child_of(root)
                .set<Lu::Component::Transform2D>({.position = {x, y}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{
                    .text = title,
                    .fontSize = 13.f,
                    .color = Lu::UI::srgb(0.86f, 0.92f, 1.f, 1.f),
                    .maxWidth = w
                });
            world.entity((std::string(name) + "_Img").c_str())
                .child_of(root)
                .set<Lu::Component::Transform2D>({.position = {x, y + 20.f}, .positionZ = 5u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIPanel{
                    .size = {w, h},
                    .useThemeSurface = false,
                    .surface = imgSurf,
                    .texture = tex
                });
        };

        // 4 Live Zero-Copy ImageTensor Viewports
        makeCard("Input", "Input Pattern (1 x 32x32)",                 20.f,  72.f, 224.f, 224.f, st.inputTex);
        makeCard("Conv1", "Conv1 Activations (6 x 28x28, 3x2 grid)",  260.f,  72.f, 384.f, 256.f, st.conv1Tex);
        makeCard("Sens",  "Adjoint Sensitivity |dJ/dx| (32x32)",       20.f, 352.f, 224.f, 224.f, st.sensTex);
        makeCard("Conv2", "Conv2 Activations (16 x 10x10, 4x4 grid)", 260.f, 352.f, 384.f, 256.f, st.conv2Tex);

        // Right-hand Controls & Telemetry Panel
        auto right = world.entity("Sec4Right")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {664.f, 72.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {556.f, 600.f},
                .glass = true,
                .title = "LeNet-5 Controls & Frechet Verification"
            });

        st.statsLabel = world.entity("Sec4StatsLbl")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 44.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "LeNet-5 Ready...",
                .fontSize = 14.f,
                .color = Lu::UI::srgb(0.32f, 0.94f, 0.64f, 1.f),
                .maxWidth = 524.f
            });

        st.gradLabel = world.entity("Sec4GradLbl")
            .child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 82.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Click [Run 4-Suite Frechet Check] or press [G]",
                .fontSize = 13.f,
                .color = Lu::UI::srgb(0.96f, 0.88f, 0.54f, 1.f),
                .maxWidth = 524.f
            });

        // Pattern buttons
        world.entity("Sec4PatHdr").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 130.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{.text = "Input Pattern [1-4]:", .fontSize = 13.f, .maxWidth = 400.f});
        const char* patNames[4] = {"Digit '3'", "Digit '8'", "Letter 'A'", "Ring+Cross"};
        for (uint32_t i = 0; i < 4; ++i) {
            world.entity(("Sec4Pat_" + std::to_string(i)).c_str()).child_of(right)
                .set<Lu::Component::Transform2D>({.position = {16.f + i * 132.f, 152.f}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = patNames[i],
                    .size = {124.f, 36.f},
                    .onClicked = [sh, i](flecs::entity) {
                        sh->patternIdx.store(i);
                        sh->rerunRequested.store(true);
                    }
                });
        }

        // Pooling buttons
        world.entity("Sec4PoolHdr").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 206.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{.text = "Pooling / Bell Labs Subsampling:", .fontSize = 13.f, .maxWidth = 400.f});
        const char* poolNames[3] = {"AvgPool2D", "Subsample2D", "MaxPool2D"};
        for (uint32_t i = 0; i < 3; ++i) {
            world.entity(("Sec4Pool_" + std::to_string(i)).c_str()).child_of(right)
                .set<Lu::Component::Transform2D>({.position = {16.f + i * 176.f, 228.f}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = poolNames[i],
                    .size = {168.f, 36.f},
                    .onClicked = [sh, i](flecs::entity) {
                        sh->poolIdx.store(i);
                        sh->rebuildRequested.store(true);
                    }
                });
        }

        // GEMM Precision & BatchNorm buttons
        world.entity("Sec4CfgHdr").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 282.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{.text = "GEMM Backend & BatchNorm2D:", .fontSize = 13.f, .maxWidth = 400.f});
        world.entity("Sec4PrecFP32").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 304.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "FP32 Tiled",
                .size = {168.f, 36.f},
                .onClicked = [sh](flecs::entity) { sh->precisionIdx.store(0); sh->rebuildRequested.store(true); }
            });
        world.entity("Sec4PrecCoop").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {192.f, 304.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "CoopMat FP16->32",
                .size = {168.f, 36.f},
                .onClicked = [sh](flecs::entity) { sh->precisionIdx.store(1); sh->rebuildRequested.store(true); }
            });
        world.entity("Sec4ToggleBN").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {368.f, 304.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Toggle BatchNorm",
                .size = {168.f, 36.f},
                .onClicked = [sh](flecs::entity) {
                    sh->useBatchNorm.store(!sh->useBatchNorm.load());
                    sh->rebuildRequested.store(true);
                }
            });

        // Actions
        world.entity("Sec4BtnReseed").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 368.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Randomize Filters [R]",
                .size = {256.f, 42.f},
                .onClicked = [sh](flecs::entity) { sh->reseedRequested.store(true); }
            });
        world.entity("Sec4BtnTarget").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {284.f, 368.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Cycle Target Class [T]",
                .size = {252.f, 42.f},
                .onClicked = [sh](flecs::entity) {
                    sh->targetClass.store((sh->targetClass.load() + 1u) % kNumClasses);
                    sh->rerunRequested.store(true);
                }
            });
        world.entity("Sec4BtnGradCheck").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 426.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Run 4-Suite Frechet Grad Check [G]",
                .size = {520.f, 46.f},
                .onClicked = [sh](flecs::entity) { sh->gradCheckRequested.store(true); }
            });

        world.entity("Sec4Info").child_of(right)
            .set<Lu::Component::Transform2D>({.position = {16.f, 492.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "All 4 viewports are zero-copy Vulkan ImageTensors updated via compute shaders.\n"
                        "Conv2D: im2col + Tiled/CoopMat GEMM + atomic-free gather col2im.\n"
                        "Flatten: zero-copy BDA metadata view (0 GPU dispatches).",
                .fontSize = 12.f,
                .color = Lu::UI::srgb(0.70f, 0.76f, 0.86f, 1.f),
                .maxWidth = 524.f
            });

        world.system("Sec4UiTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* st = w.try_get_mut<UiState>();
                if (!st || !st->shared) return;

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyR)) st->shared->reseedRequested.store(true);
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyT)) {
                        st->shared->targetClass.store((st->shared->targetClass.load() + 1u) % kNumClasses);
                        st->shared->rerunRequested.store(true);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyG)) st->shared->gradCheckRequested.store(true);
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }

                std::string dev, grad;
                float loss = 0.f, prob = 0.f;
                uint32_t pred = 0;
                uint64_t params = 0;
                {
                    std::lock_guard<std::mutex> lk(st->shared->mutex);
                    dev = st->shared->deviceLine;
                    grad = st->shared->gradCheckSummary;
                    loss = st->shared->loss;
                    pred = st->shared->predictedClass;
                    prob = st->shared->topProb;
                    params = st->shared->totalParams;
                }

                if (!dev.empty() && st->deviceLabel.is_alive()) {
                    if (auto* l = st->deviceLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != dev) { l->text = dev; st->deviceLabel.modified<Lu::Component::UILabel>(); }
                    }
                }
                if (st->statsLabel.is_alive()) {
                    const char* pNames[3] = {"AvgPool2D", "Subsample2D", "MaxPool2D"};
                    char buf[256];
                    std::snprintf(buf, sizeof(buf),
                        "Params: %llu | %s | BN: %s | %s | Target:%u Pred:%u (%.1f%%) Loss:%.3f",
                        static_cast<unsigned long long>(params),
                        pNames[st->shared->poolIdx.load() % 3u],
                        st->shared->useBatchNorm.load() ? "ON" : "OFF",
                        st->shared->precisionIdx.load() == 1u ? "CoopMat" : "FP32",
                        st->shared->targetClass.load(), pred, prob * 100.f, loss);
                    if (auto* l = st->statsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != buf) { l->text = buf; st->statsLabel.modified<Lu::Component::UILabel>(); }
                    }
                }
                if (st->gradLabel.is_alive()) {
                    if (auto* l = st->gradLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (l->text != grad) { l->text = grad; st->gradLabel.modified<Lu::Component::UILabel>(); }
                    }
                }

                if (st->shared->smokeMode.load()) {
                    ++st->smokeFrames;
                    if (st->smokeFrames == 5 && !st->smokeGradTriggered) {
                        st->smokeGradTriggered = true;
                        // Also switch to CoopMat FP16->FP32 in smoke test to verify VK_KHR_cooperative_matrix + VulkanMemoryModel!
                        st->shared->precisionIdx.store(1);
                        st->shared->rebuildRequested.store(true);
                        st->shared->gradCheckDone.store(false);
                        st->shared->gradCheckRequested.store(true);
                    }
                    if (st->smokeGradTriggered && st->shared->gradCheckDone.load(std::memory_order_acquire)) {
                        if (grad.find("[PASS]") != std::string::npos) {
                            std::cout << "[SmokeTest PASS] " << grad << "\n";
                            Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                        } else {
                            std::cerr << "[SmokeTest FAIL] " << grad << "\n";
                            Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                        }
                    }
                }
            });
    }
};

} // namespace MLSec4Demo

int main(int argc, char** argv) {
    auto shared = std::make_shared<MLSec4Demo::SharedState>();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--smoke" || arg == "--verify-grad") {
            shared->smokeMode.store(true);
        }
    }

    auto gpu = std::make_shared<MLSec4Demo::InspectorGpuState>();
    MLSec4Demo::Bootstrap::shared = shared;

    Lu::App("LuEngine — ML Section 4: Bell Labs LeNet-5 Feature-Map & Adjoint Inspector", false, 1280, 740)
        .useDefaultUI(MLSec4Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
        .setGamePreRenderComputeHook(
            [gpu, shared](uint32_t frameIndex, const Lu::Core::Command& cmd,
                          Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty) {
                gpu->recordFrame(frameIndex, cmd, textures, markDescriptorsDirty, *shared);
            },
            [gpu]() {
                gpu->shutdown();
            })
        .importModule<MLSec4Demo::Section4UiModule>()
        .run();

    MLSec4Demo::Bootstrap::shared.reset();
    return 0;
}
