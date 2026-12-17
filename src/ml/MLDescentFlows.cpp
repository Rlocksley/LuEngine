#include "MLDescentFlows.hpp"
#include "Shader.hpp"

#include <cmath>
#include <cstring>
#include <random>

namespace Lu::ML {

    std::vector<float> InitializeParameters(
        const ParameterSpace& paramSpace,
        InitKind initKind,
        uint32_t seed) {
        std::vector<float> theta(static_cast<size_t>(paramSpace.totalBytes / sizeof(float)), 0.0f);
        std::mt19937 rng(seed);

        for (const auto& slice : paramSpace.slices) {
            const size_t baseIdx = static_cast<size_t>(slice.byteOffset / sizeof(float));
            const size_t count = static_cast<size_t>(slice.elementCount);

            // 1D tensors: biases initialize to 0.0f; scale/gamma parameters (Subsample2D/BatchNorm2D) initialize to 1.0f
            if (slice.shape.rank <= 1 || initKind == InitKind::Zeros) {
                const bool isScaleParam =
                    (slice.name.size() >= 6 && slice.name.compare(slice.name.size() - 6, 6, "_scale") == 0) ||
                    (slice.name.size() >= 6 && slice.name.compare(slice.name.size() - 6, 6, "_gamma") == 0);
                if (isScaleParam && initKind != InitKind::Zeros) {
                    for (size_t i = 0; i < count; ++i) theta[baseIdx + i] = 1.0f;
                }
                continue;
            }

            uint64_t fanOut = slice.shape.dims[0];
            uint64_t fanIn  = slice.shape.dims[1];
            for (uint32_t d = 2; d < slice.shape.rank; ++d) {
                fanIn *= slice.shape.dims[d];
                fanOut *= slice.shape.dims[d];
            }

            if (initKind == InitKind::XavierUniform) {
                const float limit = std::sqrt(6.0f / static_cast<float>(fanIn + fanOut));
                std::uniform_real_distribution<float> dist(-limit, limit);
                for (size_t i = 0; i < count; ++i) theta[baseIdx + i] = dist(rng);
            } else if (initKind == InitKind::XavierNormal) {
                const float stddev = std::sqrt(2.0f / static_cast<float>(fanIn + fanOut));
                std::normal_distribution<float> dist(0.0f, stddev);
                for (size_t i = 0; i < count; ++i) theta[baseIdx + i] = dist(rng);
            } else {
                const float stddev = std::sqrt(2.0f / static_cast<float>(fanIn));
                std::normal_distribution<float> dist(0.0f, stddev);
                for (size_t i = 0; i < count; ++i) theta[baseIdx + i] = dist(rng);
            }
        }
        return theta;
    }

    namespace {
        struct SgdPC {
            uint64_t paramAddr;
            uint64_t gradAddr;
            uint64_t velocityAddr;
            uint32_t count;
            float    lr;
            float    momentum;
            float    weightDecay;
            float    gradClip;
            uint32_t pad;
        };
        static_assert(sizeof(SgdPC) == 48u);

        struct AdamWPC {
            uint64_t paramAddr;
            uint64_t gradAddr;
            uint64_t mAddr;
            uint64_t vAddr;
            uint32_t count;
            float    lr;
            float    beta1;
            float    beta2;
            float    eps;
            float    weightDecay;
            float    invBiasCorr1;
            float    invBiasCorr2;
            float    gradClip;
            uint32_t pad;
        };
        static_assert(sizeof(AdamWPC) == 72u);

        void createSimpleComputePipe(const std::string& spv, uint32_t pcSize,
                                     VkPipelineLayout& outLayout, VkPipeline& outPipe) {
            VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, pcSize};
            VkPipelineLayoutCreateInfo plInfo{};
            plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            plInfo.pushConstantRangeCount = 1;
            plInfo.pPushConstantRanges = &pcRange;
            LU_CHECK_VULKAN(
                vkCreatePipelineLayout(Core::vkDevice, &plInfo, nullptr, &outLayout),
                "MLDescentFlows", "vkCreatePipelineLayout");

            Core::Shader sh(spv);
            VkShaderModule mod = sh.createShaderModule();
            VkComputePipelineCreateInfo pipeInfo{};
            pipeInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            pipeInfo.stage.module = mod;
            pipeInfo.stage.pName = "main";
            pipeInfo.layout = outLayout;
            LU_CHECK_VULKAN(
                vkCreateComputePipelines(Core::vkDevice, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &outPipe),
                "MLDescentFlows", "vkCreateComputePipelines");
            vkDestroyShaderModule(Core::vkDevice, mod, nullptr);
        }
    } // namespace

    // =========================================================================
    // SGDDescentFlow
    // =========================================================================

    SGDDescentFlow::SGDDescentFlow(uint64_t totalParamElements, Config cfg)
        : cfg_(cfg) {
        const uint32_t n = static_cast<uint32_t>(std::max<uint64_t>(totalParamElements, 1u));
        velocityBuffer_ = BufferTensor(TensorShape::contiguous({n}), DType::FP32);
        createSimpleComputePipe("shader/ml/ml_optimizer_sgd.comp.spv", sizeof(SgdPC), layout_, pipeline_);
    }

    SGDDescentFlow::~SGDDescentFlow() {
        if (pipeline_ != VK_NULL_HANDLE && Core::vkDevice != VK_NULL_HANDLE) {
            vkDestroyPipeline(Core::vkDevice, pipeline_, nullptr);
            pipeline_ = VK_NULL_HANDLE;
        }
        if (layout_ != VK_NULL_HANDLE && Core::vkDevice != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(Core::vkDevice, layout_, nullptr);
            layout_ = VK_NULL_HANDLE;
        }
    }

    void SGDDescentFlow::resetState(VkCommandBuffer cmd) {
        vkCmdFillBuffer(cmd, velocityBuffer_.vkBuffer(), 0, VK_WHOLE_SIZE, 0);
        VkBufferMemoryBarrier2 b{};
        b.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
        b.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        b.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
        b.buffer = velocityBuffer_.vkBuffer();
        b.size = VK_WHOLE_SIZE;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.bufferMemoryBarrierCount = 1;
        dep.pBufferMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    void SGDDescentFlow::recordSliceUpdate(
        VkCommandBuffer cmd,
        VkDeviceAddress paramAddr,
        VkDeviceAddress gradAddr,
        uint64_t paramElemOffset,
        uint32_t elemCount) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
        SgdPC pc{};
        pc.paramAddr = paramAddr;
        pc.gradAddr = gradAddr;
        pc.velocityAddr = velocityBuffer_.deviceAddress() + paramElemOffset * sizeof(float);
        pc.count = elemCount;
        pc.lr = cfg_.lr;
        pc.momentum = cfg_.momentum;
        pc.weightDecay = cfg_.weightDecay;
        pc.gradClip = cfg_.gradClip;
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (elemCount + 255u) / 256u, 1u, 1u);
    }

    // =========================================================================
    // AdamWDescentFlow
    // =========================================================================

    AdamWDescentFlow::AdamWDescentFlow(uint64_t totalParamElements, Config cfg)
        : cfg_(cfg) {
        const uint32_t n = static_cast<uint32_t>(std::max<uint64_t>(totalParamElements, 1u));
        mBuffer_ = BufferTensor(TensorShape::contiguous({n}), DType::FP32);
        vBuffer_ = BufferTensor(TensorShape::contiguous({n}), DType::FP32);
        createSimpleComputePipe("shader/ml/ml_optimizer_adamw.comp.spv", sizeof(AdamWPC), layout_, pipeline_);
    }

    AdamWDescentFlow::~AdamWDescentFlow() {
        if (pipeline_ != VK_NULL_HANDLE && Core::vkDevice != VK_NULL_HANDLE) {
            vkDestroyPipeline(Core::vkDevice, pipeline_, nullptr);
            pipeline_ = VK_NULL_HANDLE;
        }
        if (layout_ != VK_NULL_HANDLE && Core::vkDevice != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(Core::vkDevice, layout_, nullptr);
            layout_ = VK_NULL_HANDLE;
        }
    }

    void AdamWDescentFlow::resetState(VkCommandBuffer cmd) {
        stepCount_ = 0;
        vkCmdFillBuffer(cmd, mBuffer_.vkBuffer(), 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(cmd, vBuffer_.vkBuffer(), 0, VK_WHOLE_SIZE, 0);
        VkBufferMemoryBarrier2 bs[2]{};
        for (int i = 0; i < 2; ++i) {
            bs[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
            bs[i].srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
            bs[i].srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            bs[i].dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            bs[i].dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
            bs[i].buffer = (i == 0) ? mBuffer_.vkBuffer() : vBuffer_.vkBuffer();
            bs[i].size = VK_WHOLE_SIZE;
        }
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.bufferMemoryBarrierCount = 2;
        dep.pBufferMemoryBarriers = bs;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    void AdamWDescentFlow::recordSliceUpdate(
        VkCommandBuffer cmd,
        VkDeviceAddress paramAddr,
        VkDeviceAddress gradAddr,
        uint64_t paramElemOffset,
        uint32_t elemCount) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
        const double t = static_cast<double>(std::max<uint64_t>(stepCount_, 1u));
        const float invCorr1 = static_cast<float>(1.0 / (1.0 - std::pow(static_cast<double>(cfg_.beta1), t)));
        const float invCorr2 = static_cast<float>(1.0 / (1.0 - std::pow(static_cast<double>(cfg_.beta2), t)));

        AdamWPC pc{};
        pc.paramAddr = paramAddr;
        pc.gradAddr = gradAddr;
        pc.mAddr = mBuffer_.deviceAddress() + paramElemOffset * sizeof(float);
        pc.vAddr = vBuffer_.deviceAddress() + paramElemOffset * sizeof(float);
        pc.count = elemCount;
        pc.lr = cfg_.lr;
        pc.beta1 = cfg_.beta1;
        pc.beta2 = cfg_.beta2;
        pc.eps = cfg_.eps;
        pc.weightDecay = cfg_.weightDecay;
        pc.invBiasCorr1 = invCorr1;
        pc.invBiasCorr2 = invCorr2;
        pc.gradClip = cfg_.gradClip;
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (elemCount + 255u) / 256u, 1u, 1u);
    }

} // namespace Lu::ML
