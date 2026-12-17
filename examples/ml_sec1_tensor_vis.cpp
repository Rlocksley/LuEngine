#include "App.hpp"
#include "MLDeviceCapabilities.hpp"
#include "MLTensor.hpp"
#include "MLTensorTransfer.hpp"
#include "Shader.hpp"

#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace MLSec1Demo {

static std::string findUiFont() {
    const char* candidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/consola.ttf",
        "asset/font/Inter-Regular.ttf",
        "asset/font/Roboto-Regular.ttf"
    };
    for (const char* path : candidates) {
        if (std::filesystem::exists(path)) {
            return path;
        }
    }
    return "";
}

struct SharedTelemetry {
    std::mutex mutex;
    std::string capsSummary{};
    std::string tensorInfo{};
    float minVal{0.0f};
    float maxVal{0.0f};
    float meanVal{0.0f};
    uint64_t completedFrames{0};
    std::atomic<uint32_t> mode{0};
    std::atomic<bool> paused{false};
    std::atomic<flecs::entity_t> previewTexEntity{0};
};

// Owns all Section 1 GPU ML resources on the active render thread.
struct TensorVisGpuState {
    static constexpr uint32_t kWidth = 256;
    static constexpr uint32_t kHeight = 256;

    struct PushConstants {
        uint64_t paramBufAddr;
        uint64_t statsBufAddr;
        uint32_t width;
        uint32_t height;
        float timeSec;
        uint32_t mode;
    };

    bool initialized{false};
    bool textureRegistered{false};
    Lu::ML::MLDeviceCapabilities caps{};
    Lu::ML::BufferTensor paramTensor{};
    Lu::ML::BufferTensor fieldTensor{};
    Lu::ML::ImageTensor image2D{};
    // Also exercise 1D, 3D, and 2DArray ImageTensors to verify creation/destruction on real hardware.
    Lu::ML::ImageTensor image1D{};
    Lu::ML::ImageTensor image3D{};
    Lu::ML::ImageTensor image2DArray{};
    Lu::ML::StagingRing stagingRing{};
    Lu::ML::ReadbackRing readbackRing{};
    Lu::ML::TimelineSemaphore timeline{};

    VkDescriptorSetLayout descSetLayout{VK_NULL_HANDLE};
    VkDescriptorPool descPool{VK_NULL_HANDLE};
    VkDescriptorSet descSet{VK_NULL_HANDLE};
    VkPipelineLayout pipelineLayout{VK_NULL_HANDLE};
    VkPipeline pipeline{VK_NULL_HANDLE};

    std::array<Lu::ML::ReadbackRing::Ticket, Lu::Core::MAX_FRAMES_IN_FLIGHT> pendingTickets{};
    std::vector<float> readbackScratch{};
    uint64_t frameCounter{0};
    std::chrono::steady_clock::time_point startTime{std::chrono::steady_clock::now()};
    float simTime{0.0f};
    std::chrono::steady_clock::time_point lastTick{std::chrono::steady_clock::now()};

    void init(SharedTelemetry& shared) {
        caps = Lu::ML::QueryDeviceCapabilities();

        paramTensor = Lu::ML::BufferTensor(Lu::ML::TensorShape::contiguous({4}), Lu::ML::DType::FP32);
        fieldTensor = Lu::ML::BufferTensor(Lu::ML::TensorShape::contiguous({kHeight, kWidth}), Lu::ML::DType::FP32);
        image2D = Lu::ML::ImageTensor::create2D(kWidth, kHeight, VK_FORMAT_R8G8B8A8_UNORM, Lu::ML::DType::U8Norm);
        image1D = Lu::ML::ImageTensor::create1D(64, VK_FORMAT_R32_SFLOAT, Lu::ML::DType::FP32);
        image3D = Lu::ML::ImageTensor::create3D(16, 16, 16, VK_FORMAT_R16_SFLOAT, Lu::ML::DType::FP16);
        image2DArray = Lu::ML::ImageTensor::create2DArray(32, 32, 8, VK_FORMAT_R16_SFLOAT, Lu::ML::DType::FP16);

        stagingRing = Lu::ML::StagingRing(1024 * 1024);
        readbackRing = Lu::ML::ReadbackRing(1024 * 1024);
        timeline = Lu::ML::TimelineSemaphore(0);
        readbackScratch.resize(kWidth * kHeight);

        // Descriptor set layout for storage image binding 0
        VkDescriptorSetLayoutBinding imgBinding{};
        imgBinding.binding = 0;
        imgBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        imgBinding.descriptorCount = 1;
        imgBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

        VkDescriptorSetLayoutCreateInfo dslInfo{};
        dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslInfo.bindingCount = 1;
        dslInfo.pBindings = &imgBinding;
        LU_CHECK_VULKAN(
            vkCreateDescriptorSetLayout(Lu::Core::vkDevice, &dslInfo, nullptr, &descSetLayout),
            "TensorVisGpuState", "vkCreateDescriptorSetLayout");

        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        LU_CHECK_VULKAN(
            vkCreateDescriptorPool(Lu::Core::vkDevice, &poolInfo, nullptr, &descPool),
            "TensorVisGpuState", "vkCreateDescriptorPool");

        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = descPool;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &descSetLayout;
        LU_CHECK_VULKAN(
            vkAllocateDescriptorSets(Lu::Core::vkDevice, &allocInfo, &descSet),
            "TensorVisGpuState", "vkAllocateDescriptorSets");

        VkDescriptorImageInfo imgInfo{};
        imgInfo.imageView = image2D.vkImageView();
        imgInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descSet;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        write.pImageInfo = &imgInfo;
        vkUpdateDescriptorSets(Lu::Core::vkDevice, 1, &write, 0, nullptr);

        VkPushConstantRange pcRange{};
        pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        pcRange.offset = 0;
        pcRange.size = sizeof(PushConstants);

        VkPipelineLayoutCreateInfo plInfo{};
        plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts = &descSetLayout;
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges = &pcRange;
        LU_CHECK_VULKAN(
            vkCreatePipelineLayout(Lu::Core::vkDevice, &plInfo, nullptr, &pipelineLayout),
            "TensorVisGpuState", "vkCreatePipelineLayout");

        Lu::Core::Shader shader("shader/ml/ml_tensor_vis.comp.spv");
        VkShaderModule shaderModule = shader.createShaderModule();

        VkComputePipelineCreateInfo pipeInfo{};
        pipeInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeInfo.stage.module = shaderModule;
        pipeInfo.stage.pName = "main";
        pipeInfo.layout = pipelineLayout;
        LU_CHECK_VULKAN(
            vkCreateComputePipelines(Lu::Core::vkDevice, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &pipeline),
            "TensorVisGpuState", "vkCreateComputePipelines");

        vkDestroyShaderModule(Lu::Core::vkDevice, shaderModule, nullptr);

        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.capsSummary = caps.summaryString();
            shared.tensorInfo =
                "BufferND: " + fieldTensor.shape().toString() + " FP32 (BDA)\n" +
                "Image2D:  " + image2D.shape().toString() + " RGBA8_UNORM (Zero-Copy UI)\n" +
                "Image1D:  " + image1D.shape().toString() + " R32F | " +
                "Image3D: " + image3D.shape().toString() + " R16F\n" +
                "Image2DArray (4D-like): " + image2DArray.shape().toString() + " R16F";
        }

        std::cout << "\n=== Lu::ML Section 1 Device Capabilities ===\n"
                  << caps.summaryString() << "\n\n";

        initialized = true;
    }

    void recordFrame(uint32_t frameIndex, const Lu::Core::Command& cmd,
                     Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty,
                     SharedTelemetry& shared) {
        if (!initialized) {
            init(shared);
        }

        const auto now = std::chrono::steady_clock::now();
        const float dt = std::chrono::duration<float>(now - lastTick).count();
        lastTick = now;
        if (!shared.paused.load(std::memory_order_relaxed)) {
            simTime += dt;
        }

        // Read back the previous submission from this frame slot (guaranteed complete by frame fence!).
        if (pendingTickets[frameIndex].valid()) {
            readbackRing.readTyped<float>(pendingTickets[frameIndex], readbackScratch.data(), readbackScratch.size());
            float mn = readbackScratch[0];
            float mx = readbackScratch[0];
            double sum = 0.0;
            for (float v : readbackScratch) {
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                sum += v;
            }
            const float mean = static_cast<float>(sum / static_cast<double>(readbackScratch.size()));
            {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.minVal = mn;
                shared.maxVal = mx;
                shared.meanVal = mean;
                shared.completedFrames++;
            }
        }

        // Register Image2D tensor into TexturePackage once previewTexEntity is published by ECS.
        const flecs::entity_t texEnt = shared.previewTexEntity.load(std::memory_order_acquire);
        if (!textureRegistered && texEnt != 0) {
            Lu::Core::TextureParameters tp{};
            tp.minFilter = VK_FILTER_LINEAR;
            tp.magFilter = VK_FILTER_LINEAR;
            tp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            tp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            tp.anisotropyEnable = VK_FALSE;
            textures.registerExternalImageView(
                texEnt, kWidth, kHeight, image2D.vkFormat(),
                image2D.vkImage(), image2D.vkImageView(), tp);
            textureRegistered = true;
            markDescriptorsDirty = true;
        }

        stagingRing.beginFrame(frameIndex);
        readbackRing.beginFrame(frameIndex);

        // Upload live wave parameters via StagingRing -> BufferTensor (BDA).
        const float params[4] = {
            3.2f + 0.8f * std::sin(simTime * 0.45f),
            4.5f + 0.6f * std::cos(simTime * 0.35f),
            simTime * 0.5f,
            1.0f
        };
        stagingRing.uploadToBuffer(cmd.vkCommandBuffer, frameIndex, params, sizeof(params), paramTensor);

        // Transition ImageTensor -> GENERAL for compute write.
        image2D.recordLayoutTransition(
            cmd.vkCommandBuffer,
            VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

        vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                                pipelineLayout, 0, 1, &descSet, 0, nullptr);

        PushConstants pc{};
        pc.paramBufAddr = paramTensor.deviceAddress();
        pc.statsBufAddr = fieldTensor.deviceAddress();
        pc.width = kWidth;
        pc.height = kHeight;
        pc.timeSec = simTime;
        pc.mode = shared.mode.load(std::memory_order_relaxed);
        vkCmdPushConstants(cmd.vkCommandBuffer, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(PushConstants), &pc);

        vkCmdDispatch(cmd.vkCommandBuffer, (kWidth + 15u) / 16u, (kHeight + 15u) / 16u, 1u);

        // Transition ImageTensor -> SHADER_READ_ONLY_OPTIMAL so LuEngine's 2D UI samples it zero-copy!
        image2D.recordLayoutTransition(
            cmd.vkCommandBuffer,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

        // Record non-blocking GPU->CPU readback of the scalar field BufferTensor.
        pendingTickets[frameIndex] = readbackRing.recordReadback(
            cmd.vkCommandBuffer, frameIndex, fieldTensor, 0,
            kWidth * kHeight * sizeof(float), ++frameCounter);
    }

    void shutdown() {
        if (!initialized) return;
        if (pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(Lu::Core::vkDevice, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
        if (pipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(Lu::Core::vkDevice, pipelineLayout, nullptr);
            pipelineLayout = VK_NULL_HANDLE;
        }
        if (descPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(Lu::Core::vkDevice, descPool, nullptr);
            descPool = VK_NULL_HANDLE;
        }
        if (descSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(Lu::Core::vkDevice, descSetLayout, nullptr);
            descSetLayout = VK_NULL_HANDLE;
        }
        timeline.destroy();
        readbackRing.destroy();
        stagingRing.destroy();
        image2DArray.destroy();
        image3D.destroy();
        image1D.destroy();
        image2D.destroy();
        fieldTensor.destroy();
        paramTensor.destroy();
        initialized = false;
    }
};

struct DemoBootstrap {
    static inline std::shared_ptr<SharedTelemetry> shared{};
    static inline bool smokeTest{false};
};

struct DemoState {
    std::shared_ptr<SharedTelemetry> shared{};
    flecs::entity capsLabel{};
    flecs::entity tensorLabel{};
    flecs::entity statsLabel{};
    flecs::entity meanBar{};
    flecs::entity btnMode{};
    flecs::entity btnPause{};
    flecs::entity previewTex{};
    bool headlessAutoExit{false};
    float elapsed{0.0f};
};

struct Section1UiModule {
    explicit Section1UiModule(flecs::world& world) {
        auto& st = world.ensure<DemoState>();
        st.shared = DemoBootstrap::shared;
        st.headlessAutoExit = DemoBootstrap::smokeTest;

        // Create the placeholder texture entity that GPU will bind to Image2D tensor zero-copy.
        st.previewTex = world.entity("ML::Sec1PreviewImageTensor");
        if (st.shared) {
            st.shared->previewTexEntity.store(st.previewTex.id(), std::memory_order_release);
        }

        // Main outer panel
        auto root = world.entity("MLSec1Root")
            .set<Lu::Component::Transform2D>({.position = {40.f, 40.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1180.f, 640.f},
                .glass = true,
                .title = "Lu::ML Section 1 — Vulkan 1.3 / VK_KHR_* Capabilities & Zero-Copy ImageTensor"
            });

        // Left: Live 256x256 ImageTensor preview rendered inside a UIPanel (scaled to 440x440)
        Lu::Component::UISurface imgSurf{};
        imgSurf.fill = {1.f, 1.f, 1.f, 1.f};
        imgSurf.border = Lu::UI::srgb(0.28f, 0.82f, 0.98f, 1.f);
        imgSurf.borderWidth = 2.0f;
        imgSurf.cornerRadius = 8.0f;

        world.entity("MLSec1PreviewPanel")
            .set(flecs::Parent{root})
            .set<Lu::Component::Transform2D>({.position = {28.f, 64.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {440.f, 440.f},
                .useThemeSurface = false,
                .surface = imgSurf,
                .texture = st.previewTex
            });

        // Buttons below the preview
        auto sharedPtr = st.shared;
        st.btnMode = world.entity("MLSec1BtnMode")
            .set(flecs::Parent{root})
            .set<Lu::Component::Transform2D>({.position = {28.f, 524.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Mode: Wave Field [M]",
                .size = {210.f, 44.f},
                .onClicked = [sharedPtr](flecs::entity btnEnt) {
                    if (!sharedPtr) return;
                    const uint32_t next = (sharedPtr->mode.load() + 1u) % 2u;
                    sharedPtr->mode.store(next, std::memory_order_relaxed);
                    if (auto* btn = btnEnt.try_get_mut<Lu::Component::UIButton>()) {
                        btn->text = (next == 0u) ? "Mode: Wave Field [M]" : "Mode: Gabor Kernel [M]";
                        btnEnt.modified<Lu::Component::UIButton>();
                    }
                }
            });

        st.btnPause = world.entity("MLSec1BtnPause")
            .set(flecs::Parent{root})
            .set<Lu::Component::Transform2D>({.position = {258.f, 524.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Pause [Space]",
                .size = {210.f, 44.f},
                .onClicked = [sharedPtr](flecs::entity btnEnt) {
                    if (!sharedPtr) return;
                    const bool next = !sharedPtr->paused.load();
                    sharedPtr->paused.store(next, std::memory_order_relaxed);
                    if (auto* btn = btnEnt.try_get_mut<Lu::Component::UIButton>()) {
                        btn->text = next ? "Resume [Space]" : "Pause [Space]";
                        btnEnt.modified<Lu::Component::UIButton>();
                    }
                }
            });

        // Right column: Device capabilities, tensor inventory, and live readback telemetry
        auto infoPanel = world.entity("MLSec1InfoPanel")
            .set(flecs::Parent{root})
            .set<Lu::Component::Transform2D>({.position = {496.f, 64.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {656.f, 504.f},
                .glass = true,
                .title = "Probed Hardware & Live ReadbackRing Telemetry"
            });

        st.capsLabel = world.entity("MLSec1CapsLabel")
            .set(flecs::Parent{infoPanel})
            .set<Lu::Component::Transform2D>({.position = {20.f, 52.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Probing Vulkan 1.3 capabilities...",
                .fontSize = 18.f,
                .color = Lu::UI::srgb(0.88f, 0.94f, 1.0f, 1.f),
                .maxWidth = 616.f
            });

        st.tensorLabel = world.entity("MLSec1TensorLabel")
            .set(flecs::Parent{infoPanel})
            .set<Lu::Component::Transform2D>({.position = {20.f, 250.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Allocating BufferND + Image1D/2D/3D/2DArray...",
                .fontSize = 17.f,
                .color = Lu::UI::srgb(0.45f, 0.88f, 0.98f, 1.f),
                .maxWidth = 616.f
            });

        st.statsLabel = world.entity("MLSec1StatsLabel")
            .set(flecs::Parent{infoPanel})
            .set<Lu::Component::Transform2D>({.position = {20.f, 368.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "ReadbackRing: waiting for first completed GPU frame...",
                .fontSize = 18.f,
                .color = Lu::UI::srgb(0.32f, 0.92f, 0.62f, 1.f),
                .maxWidth = 616.f
            });

        st.meanBar = world.entity("MLSec1MeanBar")
            .set(flecs::Parent{infoPanel})
            .set<Lu::Component::Transform2D>({.position = {20.f, 434.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIProgressBar{
                .value = 0.5f,
                .size = {616.f, 30.f},
                .label = "Live Field Mean (GPU -> CPU ReadbackRing)"
            });

        // Update system: handles keyboard shortcuts and telemetry label refresh
        world.system("MLSec1UpdateSystem")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* st = w.try_get_mut<DemoState>();
                if (!st || !st->shared) return;

                st->elapsed += it.delta_time();

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyM)) {
                        const uint32_t next = (st->shared->mode.load() + 1u) % 2u;
                        st->shared->mode.store(next, std::memory_order_relaxed);
                        if (st->btnMode.is_alive()) {
                            if (auto* btn = st->btnMode.try_get_mut<Lu::Component::UIButton>()) {
                                btn->text = (next == 0u) ? "Mode: Wave Field [M]" : "Mode: Gabor Kernel [M]";
                                st->btnMode.modified<Lu::Component::UIButton>();
                            }
                        }
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) {
                        const bool next = !st->shared->paused.load();
                        st->shared->paused.store(next, std::memory_order_relaxed);
                        if (st->btnPause.is_alive()) {
                            if (auto* btn = st->btnPause.try_get_mut<Lu::Component::UIButton>()) {
                                btn->text = next ? "Resume [Space]" : "Pause [Space]";
                                st->btnPause.modified<Lu::Component::UIButton>();
                            }
                        }
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }

                std::string capsStr, tensorStr;
                float mn = 0.f, mx = 0.f, mean = 0.f;
                uint64_t frames = 0;
                {
                    std::lock_guard<std::mutex> lock(st->shared->mutex);
                    capsStr = st->shared->capsSummary;
                    tensorStr = st->shared->tensorInfo;
                    mn = st->shared->minVal;
                    mx = st->shared->maxVal;
                    mean = st->shared->meanVal;
                    frames = st->shared->completedFrames;
                }

                if (!capsStr.empty() && st->capsLabel.is_alive()) {
                    if (auto* lbl = st->capsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (lbl->text != capsStr) {
                            lbl->text = capsStr;
                            st->capsLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }
                if (!tensorStr.empty() && st->tensorLabel.is_alive()) {
                    if (auto* lbl = st->tensorLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (lbl->text != tensorStr) {
                            lbl->text = tensorStr;
                            st->tensorLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }
                if (frames > 0 && st->statsLabel.is_alive()) {
                    char buf[256];
                    std::snprintf(buf, sizeof(buf),
                        "ReadbackRing #%llu | min = %.4f | max = %.4f | mean = %.4f",
                        static_cast<unsigned long long>(frames), mn, mx, mean);
                    if (auto* lbl = st->statsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        lbl->text = buf;
                        st->statsLabel.modified<Lu::Component::UILabel>();
                    }
                    if (auto* bar = st->meanBar.try_get_mut<Lu::Component::UIProgressBar>()) {
                        bar->value = mean;
                        st->meanBar.modified<Lu::Component::UIProgressBar>();
                    }
                }

                if (st->headlessAutoExit && frames >= 10) {
                    std::cout << "[SmokeTest PASS] Completed " << frames
                              << " GPU compute + ReadbackRing frames (min=" << mn
                              << ", max=" << mx << ", mean=" << mean << ")\n";
                    Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                }
            });
    }
};

} // namespace MLSec1Demo

int main(int argc, char** argv) {
    bool smokeTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke") {
            smokeTest = true;
        }
    }

    auto shared = std::make_shared<MLSec1Demo::SharedTelemetry>();
    auto gpu = std::make_shared<MLSec1Demo::TensorVisGpuState>();
    MLSec1Demo::DemoBootstrap::shared = shared;
    MLSec1Demo::DemoBootstrap::smokeTest = smokeTest;

    Lu::App app("LuEngine — ML Section 1: Vulkan 1.3 Tensors & Capabilities", false, 1280, 740);
    app.useDefaultUI(MLSec1Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
       .setGamePreRenderComputeHook(
           [gpu, shared](uint32_t frameIndex, const Lu::Core::Command& cmd,
                         Lu::Core::TexturePackage& textures, bool& markDescriptorsDirty) {
               gpu->recordFrame(frameIndex, cmd, textures, markDescriptorsDirty, *shared);
           },
           [gpu]() {
               gpu->shutdown();
           })
       .importModule<MLSec1Demo::Section1UiModule>()
       .run();

    MLSec1Demo::DemoBootstrap::shared.reset();
    return 0;
}
