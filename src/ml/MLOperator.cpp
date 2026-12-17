#include "MLOperator.hpp"
#include "Shader.hpp"

namespace Lu::ML {

    TensorShape TensorPortDesc::concreteShape(uint32_t batchSize) const {
        if (batchMode == BatchAxisMode::BatchIndependent) {
            return sampleShape;
        }
        std::vector<uint32_t> dims;
        dims.reserve(sampleShape.rank + 1);
        dims.push_back(batchSize > 0 ? batchSize : 1u);
        for (uint32_t i = 0; i < sampleShape.rank; ++i) {
            dims.push_back(sampleShape.dims[i]);
        }
        return TensorShape::contiguous(dims);
    }

    void CompiledOperatorPipeline::destroy() {
        if (pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(Core::vkDevice, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
        if (pipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(Core::vkDevice, pipelineLayout, nullptr);
            pipelineLayout = VK_NULL_HANDLE;
        }
        if (descriptorSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(Core::vkDevice, descriptorSetLayout, nullptr);
            descriptorSetLayout = VK_NULL_HANDLE;
        }
        storageImageBindingCount = 0;
    }

    CompiledOperatorPipeline CompileOperatorPipeline(const ElementaryOperator& op) {
        CompiledOperatorPipeline out{};
        out.storageImageBindingCount = op.storageImageBindingCount();

        if (out.storageImageBindingCount > 0) {
            std::vector<VkDescriptorSetLayoutBinding> bindings(out.storageImageBindingCount);
            for (uint32_t i = 0; i < out.storageImageBindingCount; ++i) {
                bindings[i].binding = i;
                bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                bindings[i].descriptorCount = 1;
                bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            }
            VkDescriptorSetLayoutCreateInfo dslInfo{};
            dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            dslInfo.bindingCount = static_cast<uint32_t>(bindings.size());
            dslInfo.pBindings = bindings.data();
            LU_CHECK_VULKAN(
                vkCreateDescriptorSetLayout(Core::vkDevice, &dslInfo, nullptr, &out.descriptorSetLayout),
                "CompileOperatorPipeline", "vkCreateDescriptorSetLayout");
        }

        VkPushConstantRange pcRange{};
        pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        pcRange.offset = 0;
        pcRange.size = op.pushConstantSize();

        VkPipelineLayoutCreateInfo plInfo{};
        plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plInfo.setLayoutCount = (out.descriptorSetLayout != VK_NULL_HANDLE) ? 1u : 0u;
        plInfo.pSetLayouts = (out.descriptorSetLayout != VK_NULL_HANDLE) ? &out.descriptorSetLayout : nullptr;
        plInfo.pushConstantRangeCount = (pcRange.size > 0) ? 1u : 0u;
        plInfo.pPushConstantRanges = (pcRange.size > 0) ? &pcRange : nullptr;

        LU_CHECK_VULKAN(
            vkCreatePipelineLayout(Core::vkDevice, &plInfo, nullptr, &out.pipelineLayout),
            "CompileOperatorPipeline", "vkCreatePipelineLayout");

        Core::Shader shader(op.spirvPath());
        VkShaderModule shaderModule = shader.createShaderModule();

        VkComputePipelineCreateInfo pipeInfo{};
        pipeInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeInfo.stage.module = shaderModule;
        pipeInfo.stage.pName = "main";
        pipeInfo.layout = out.pipelineLayout;

        LU_CHECK_VULKAN(
            vkCreateComputePipelines(Core::vkDevice, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &out.pipeline),
            "CompileOperatorPipeline", "vkCreateComputePipelines");

        vkDestroyShaderModule(Core::vkDevice, shaderModule, nullptr);
        return out;
    }

} // namespace Lu::ML
