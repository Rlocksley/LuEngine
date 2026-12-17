#pragma once

#include "Global.hpp"
#include "Device.hpp"
#include "PhysicalDevice.hpp"
#include "Shader.hpp"
#include "Buffer.hpp"
#include "PipelineConfig.hpp"
#include "PipelineBase.hpp"

namespace Lu{
    namespace Core{

        // Full low-level Vulkan pipeline creation parameters used internally by engine packages.
        struct InternalGraphicsPipelineConfig{
            std::string vertexShader;
            std::string fragmentShader;

            VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
            VkPolygonMode polygonMode{VK_POLYGON_MODE_FILL};
            VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
            VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
            VkSampleCountFlagBits sampleCount{VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM};
            bool depthTestEnable{true};
            bool depthWriteEnable{true};
            VkCompareOp depthCompareOp{VK_COMPARE_OP_LESS};
            bool hasColorAttachments{true};
            std::vector<VkFormat> colorAttachments{};
            VkFormat depthAttachmentFormat{VK_FORMAT_D32_SFLOAT};
            bool blendEnable{false};
            VkBlendFactor srcColorBlendFactor{VK_BLEND_FACTOR_SRC_ALPHA};
            VkBlendFactor dstColorBlendFactor{VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
            VkBlendFactor srcAlphaBlendFactor{VK_BLEND_FACTOR_ONE};
            VkBlendFactor dstAlphaBlendFactor{VK_BLEND_FACTOR_ZERO};
            std::vector<VkPipelineColorBlendAttachmentState> colorBlendAttachments{};
            bool alphaToCoverageEnable{false};
            bool dynamicViewportScissor{false};
            bool dynamicViewportCount{false};
            bool depthClampEnable{false};
            bool depthBiasEnable{false};
            float depthBiasConstantFactor{0.0f};
            float depthBiasSlopeFactor{0.0f};
        };

        template<typename Vertex>
        class GraphicsPipeline : public PipelineBase {

            public:
                GraphicsPipeline() = default;
                virtual ~GraphicsPipeline(){}

                void create(const VkPipelineLayout& pipelineLayout, const bool depthVertexMode, const InternalGraphicsPipelineConfig& config);
                void createOpaque(const VkPipelineLayout& pipelineLayout, const GraphicsPipelineConfig& config);
                void createTransparentWboit(const VkPipelineLayout& pipelineLayout, const TransparentGraphicsPipelineConfig& config);
                void createVolumetric(const VkPipelineLayout& pipelineLayout, const VolumetricGraphicsPipelineConfig& config);
                void createOpaque2D(const VkPipelineLayout& pipelineLayout, const Graphics2DPipelineConfig& config);
                void createTransparent2D(const VkPipelineLayout& pipelineLayout, const TransparentGraphics2DPipelineConfig& config);
        };

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::createOpaque(const VkPipelineLayout& pipelineLayout, const GraphicsPipelineConfig& config) {
            InternalGraphicsPipelineConfig internal{};
            internal.vertexShader = config.vertexShader;
            internal.fragmentShader = config.fragmentShader;
            internal.topology = config.topology;
            internal.polygonMode = config.polygonMode;
            internal.cullMode = config.cullMode;
            internal.frontFace = config.frontFace;
            internal.depthTestEnable = config.depthTestEnable;
            internal.depthWriteEnable = true;
            internal.depthCompareOp = config.depthCompareOp;
            internal.depthAttachmentFormat = depthVkFormat;
            internal.blendEnable = false;
            create(pipelineLayout, false, internal);
        }

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::createTransparentWboit(const VkPipelineLayout& pipelineLayout, const TransparentGraphicsPipelineConfig& config) {
            InternalGraphicsPipelineConfig internal{};
            internal.vertexShader = config.vertexShader;
            internal.fragmentShader = config.fragmentShader;
            internal.topology = config.topology;
            internal.polygonMode = config.polygonMode;
            internal.cullMode = config.cullMode;
            internal.frontFace = config.frontFace;
            internal.depthTestEnable = config.depthTestEnable;
            internal.depthWriteEnable = false;
            internal.depthCompareOp = config.depthCompareOp;
            internal.colorAttachments = {oitAccumVkFormat, oitRevealVkFormat};
            internal.depthAttachmentFormat = depthVkFormat;

            VkPipelineColorBlendAttachmentState accumBlend{};
            accumBlend.colorWriteMask =
                VK_COLOR_COMPONENT_R_BIT |
                VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT |
                VK_COLOR_COMPONENT_A_BIT;
            accumBlend.blendEnable = VK_TRUE;
            accumBlend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            accumBlend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            accumBlend.colorBlendOp = VK_BLEND_OP_ADD;
            accumBlend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            accumBlend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            accumBlend.alphaBlendOp = VK_BLEND_OP_ADD;

            VkPipelineColorBlendAttachmentState revealBlend{};
            revealBlend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
            revealBlend.blendEnable = VK_TRUE;
            revealBlend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            revealBlend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            revealBlend.colorBlendOp = VK_BLEND_OP_ADD;
            revealBlend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            revealBlend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            revealBlend.alphaBlendOp = VK_BLEND_OP_ADD;

            internal.colorBlendAttachments = {accumBlend, revealBlend};
            create(pipelineLayout, false, internal);
        }

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::createVolumetric(
            const VkPipelineLayout& pipelineLayout,
            const VolumetricGraphicsPipelineConfig& config)
        {
            InternalGraphicsPipelineConfig internal{};
            internal.vertexShader = config.vertexShader;
            internal.fragmentShader = config.fragmentShader;
            internal.topology = config.topology;
            internal.polygonMode = config.polygonMode;
            internal.cullMode = config.cullMode;
            internal.frontFace = config.frontFace;
            internal.sampleCount = VK_SAMPLE_COUNT_1_BIT;
            internal.depthTestEnable = false;
            internal.depthWriteEnable = false;
            internal.hasColorAttachments = true;
            internal.colorAttachments = {VK_FORMAT_R16G16B16A16_SFLOAT};
            internal.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
            internal.blendEnable = true;
            internal.srcColorBlendFactor = config.srcColorBlendFactor;
            internal.dstColorBlendFactor = config.dstColorBlendFactor;
            internal.srcAlphaBlendFactor = config.srcAlphaBlendFactor;
            internal.dstAlphaBlendFactor = config.dstAlphaBlendFactor;
            internal.dynamicViewportScissor = true;
            create(pipelineLayout, false, internal);
        }

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::createOpaque2D(const VkPipelineLayout& pipelineLayout, const Graphics2DPipelineConfig& config) {
            InternalGraphicsPipelineConfig internal{};
            internal.vertexShader = config.vertexShader;
            internal.fragmentShader = config.fragmentShader;
            internal.cullMode = config.cullMode;
            internal.frontFace = config.frontFace;
            internal.depthTestEnable = config.depthTestEnable;
            internal.depthWriteEnable = config.depthTestEnable;
            internal.depthCompareOp = config.depthCompareOp;
            internal.depthAttachmentFormat = depthVkFormat;
            internal.blendEnable = false;
            internal.alphaToCoverageEnable = config.alphaToCoverageEnable;
            create(pipelineLayout, false, internal);
        }

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::createTransparent2D(const VkPipelineLayout& pipelineLayout, const TransparentGraphics2DPipelineConfig& config) {
            InternalGraphicsPipelineConfig internal{};
            internal.vertexShader = config.vertexShader;
            internal.fragmentShader = config.fragmentShader;
            internal.cullMode = config.cullMode;
            internal.frontFace = config.frontFace;
            internal.depthTestEnable = config.depthTestEnable;
            internal.depthWriteEnable = false;
            internal.depthCompareOp = config.depthCompareOp;
            internal.depthAttachmentFormat = depthVkFormat;
            internal.blendEnable = true;
            internal.srcColorBlendFactor = config.srcColorBlendFactor;
            internal.dstColorBlendFactor = config.dstColorBlendFactor;
            internal.alphaToCoverageEnable = false;
            create(pipelineLayout, false, internal);
        }

        template<typename Vertex>
        void GraphicsPipeline<Vertex>::create(const VkPipelineLayout& pipelineLayout, const bool depthVertexMode, const InternalGraphicsPipelineConfig& config) {
            std::vector<VkPipelineShaderStageCreateInfo> shaderStages{};
            {
                LU_ASSERT(!config.vertexShader.empty(), "GraphicsPipeline", "build", "Vertex shader path must be set.");
                Shader vertexShader(config.vertexShader);
                VkPipelineShaderStageCreateInfo shaderStage{};
                shaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
                shaderStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
                shaderStage.module = vertexShader.createShaderModule();
                shaderStage.pName = "main";
                shaderStages.push_back(shaderStage);
            }

            if(!config.fragmentShader.empty()){
                Shader fragmentShader(config.fragmentShader);
                VkPipelineShaderStageCreateInfo shaderStage{};
                shaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
                shaderStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
                shaderStage.module = fragmentShader.createShaderModule();
                shaderStage.pName = "main";
                shaderStages.push_back(shaderStage);
            }

            VkPipelineVertexInputStateCreateInfo vertexInputStateCreateInfo{};
            vertexInputStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

            VkVertexInputBindingDescription vertexInputBinding = Vertex::getBindingDescription();
            std::vector<VkVertexInputAttributeDescription> vertexInputAttributes = depthVertexMode
                ? Vertex::getDepthAttributeDescriptions()
                : Vertex::getAttributeDescriptions();

            const bool hasVertexBinding = (vertexInputBinding.stride > 0);
            vertexInputStateCreateInfo.vertexBindingDescriptionCount = hasVertexBinding ? 1u : 0u;
            vertexInputStateCreateInfo.pVertexBindingDescriptions = hasVertexBinding ? &vertexInputBinding : nullptr;
            vertexInputStateCreateInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(vertexInputAttributes.size());
            vertexInputStateCreateInfo.pVertexAttributeDescriptions = vertexInputAttributes.empty() ? nullptr : vertexInputAttributes.data();

            VkPipelineInputAssemblyStateCreateInfo inputAssemblyStateCreateInfo{};
            inputAssemblyStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            inputAssemblyStateCreateInfo.topology = config.topology;
            inputAssemblyStateCreateInfo.primitiveRestartEnable = VK_FALSE;

            VkViewport viewport{};
            viewport.x = 0.f;
            viewport.y = 0.f;
            viewport.width = static_cast<float>(vkExtent2D.width);
            viewport.height = static_cast<float>(vkExtent2D.height);
            viewport.minDepth = 0.f;
            viewport.maxDepth = 1.f;

            VkRect2D scissor{};
            scissor.offset = {0, 0};
            scissor.extent = vkExtent2D;

            VkPipelineViewportStateCreateInfo viewportStateCreateInfo{};
            viewportStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
            if (config.dynamicViewportCount) {
                viewportStateCreateInfo.viewportCount = 0;
                viewportStateCreateInfo.pViewports = nullptr;
                viewportStateCreateInfo.scissorCount = 0;
                viewportStateCreateInfo.pScissors = nullptr;
            } else {
                viewportStateCreateInfo.viewportCount = 1;
                viewportStateCreateInfo.pViewports = &viewport;
                viewportStateCreateInfo.scissorCount = 1;
                viewportStateCreateInfo.pScissors = &scissor;
            }

            VkPipelineRasterizationStateCreateInfo rasterizationStateCreateInfo{};
            rasterizationStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            rasterizationStateCreateInfo.depthClampEnable = config.depthClampEnable ? VK_TRUE : VK_FALSE;
            rasterizationStateCreateInfo.rasterizerDiscardEnable = VK_FALSE;
            rasterizationStateCreateInfo.polygonMode = config.polygonMode;
            rasterizationStateCreateInfo.cullMode = config.cullMode;
            rasterizationStateCreateInfo.frontFace = config.frontFace;
            rasterizationStateCreateInfo.lineWidth = 1.f;
            rasterizationStateCreateInfo.depthBiasEnable = config.depthBiasEnable ? VK_TRUE : VK_FALSE;
            rasterizationStateCreateInfo.depthBiasConstantFactor = config.depthBiasConstantFactor;
            rasterizationStateCreateInfo.depthBiasSlopeFactor = config.depthBiasSlopeFactor;

            VkPipelineMultisampleStateCreateInfo multisampleStateCreateInfo{};
            multisampleStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            multisampleStateCreateInfo.rasterizationSamples = config.sampleCount == VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM ? vkSampleCountFlagBits : config.sampleCount;
            multisampleStateCreateInfo.minSampleShading = 0.0f;
            multisampleStateCreateInfo.sampleShadingEnable = VK_FALSE;
            multisampleStateCreateInfo.alphaToCoverageEnable = config.alphaToCoverageEnable ? VK_TRUE : VK_FALSE;

            VkPipelineDepthStencilStateCreateInfo depthStencilStateCreateInfo{};
            depthStencilStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            depthStencilStateCreateInfo.depthTestEnable = config.depthTestEnable ? VK_TRUE : VK_FALSE;
            depthStencilStateCreateInfo.depthWriteEnable = config.depthWriteEnable ? VK_TRUE : VK_FALSE;
            depthStencilStateCreateInfo.depthCompareOp = config.depthCompareOp;
            depthStencilStateCreateInfo.depthBoundsTestEnable = VK_FALSE;
            depthStencilStateCreateInfo.stencilTestEnable = VK_FALSE;

            VkPipelineRenderingCreateInfo renderingInfo{};
            renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
            uint32_t colorCount = 0;
            const VkFormat* colorFormats = nullptr;
            if (config.hasColorAttachments) {
                if (config.colorAttachments.empty()) {
                    colorCount = 1u;
                    colorFormats = &vkSurfaceFormatKHR.format;
                } else {
                    colorCount = static_cast<uint32_t>(config.colorAttachments.size());
                    colorFormats = config.colorAttachments.data();
                }
            }
            renderingInfo.colorAttachmentCount = colorCount;
            renderingInfo.pColorAttachmentFormats = colorFormats;
            renderingInfo.depthAttachmentFormat = config.depthAttachmentFormat;
            renderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
            renderingInfo.viewMask = 0;

            std::vector<VkPipelineColorBlendAttachmentState> colorBlendAttachments;
            if (!config.colorBlendAttachments.empty()) {
                LU_ASSERT(config.colorBlendAttachments.size() == colorCount,
                    "GraphicsPipeline", "create", "colorBlendAttachments count must match color attachment count.")
                colorBlendAttachments = config.colorBlendAttachments;
            } else {
                VkPipelineColorBlendAttachmentState colorBlendAttachmentState{};
                colorBlendAttachmentState.colorWriteMask =
                    VK_COLOR_COMPONENT_R_BIT |
                    VK_COLOR_COMPONENT_G_BIT |
                    VK_COLOR_COMPONENT_B_BIT |
                    VK_COLOR_COMPONENT_A_BIT;
                colorBlendAttachmentState.blendEnable = config.blendEnable ? VK_TRUE : VK_FALSE;
                colorBlendAttachmentState.srcColorBlendFactor = config.srcColorBlendFactor;
                colorBlendAttachmentState.dstColorBlendFactor = config.dstColorBlendFactor;
                colorBlendAttachmentState.colorBlendOp = VK_BLEND_OP_ADD;
                colorBlendAttachmentState.srcAlphaBlendFactor = config.srcAlphaBlendFactor;
                colorBlendAttachmentState.dstAlphaBlendFactor = config.dstAlphaBlendFactor;
                colorBlendAttachmentState.alphaBlendOp = VK_BLEND_OP_ADD;
                colorBlendAttachments.assign(colorCount, colorBlendAttachmentState);
            }

            VkPipelineColorBlendStateCreateInfo colorBlendStateCreateInfo{};
            colorBlendStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            colorBlendStateCreateInfo.logicOpEnable = VK_FALSE;
            colorBlendStateCreateInfo.logicOp = VK_LOGIC_OP_COPY;
            colorBlendStateCreateInfo.attachmentCount = colorCount;
            colorBlendStateCreateInfo.pAttachments = colorBlendAttachments.empty()
                ? nullptr
                : colorBlendAttachments.data();

            std::array<VkDynamicState, 2> dynamicStates = config.dynamicViewportCount
                ? std::array<VkDynamicState, 2>{
                    VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,
                    VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT
                }
                : std::array<VkDynamicState, 2>{
                    VK_DYNAMIC_STATE_VIEWPORT,
                    VK_DYNAMIC_STATE_SCISSOR
                };
            VkPipelineDynamicStateCreateInfo dynamicStateCreateInfo{};
            dynamicStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            dynamicStateCreateInfo.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
            dynamicStateCreateInfo.pDynamicStates = dynamicStates.data();

            VkGraphicsPipelineCreateInfo graphicsPipelineCreateInfo{};
            graphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            graphicsPipelineCreateInfo.stageCount = static_cast<uint32_t>(shaderStages.size());
            graphicsPipelineCreateInfo.pStages = shaderStages.data();
            graphicsPipelineCreateInfo.pVertexInputState = &vertexInputStateCreateInfo;
            graphicsPipelineCreateInfo.pInputAssemblyState = &inputAssemblyStateCreateInfo;
            graphicsPipelineCreateInfo.pViewportState = &viewportStateCreateInfo;
            graphicsPipelineCreateInfo.pRasterizationState = &rasterizationStateCreateInfo;
            graphicsPipelineCreateInfo.pMultisampleState = &multisampleStateCreateInfo;
            graphicsPipelineCreateInfo.pDepthStencilState = &depthStencilStateCreateInfo;
            graphicsPipelineCreateInfo.pColorBlendState = config.hasColorAttachments ? &colorBlendStateCreateInfo : nullptr;
            graphicsPipelineCreateInfo.pDynamicState = (config.dynamicViewportScissor || config.dynamicViewportCount) ? &dynamicStateCreateInfo : nullptr;
            graphicsPipelineCreateInfo.layout = pipelineLayout;
            graphicsPipelineCreateInfo.pNext = &renderingInfo;
            graphicsPipelineCreateInfo.renderPass = VK_NULL_HANDLE;
            graphicsPipelineCreateInfo.subpass = 0;
            graphicsPipelineCreateInfo.basePipelineHandle = VK_NULL_HANDLE;
            graphicsPipelineCreateInfo.basePipelineIndex = -1;

            LU_CHECK_VULKAN(
                vkCreateGraphicsPipelines(vkDevice, VK_NULL_HANDLE, 1, &graphicsPipelineCreateInfo, nullptr, &pipeline),
                "GraphicsPipeline::build",
                "vkCreateGraphicsPipelines"
            )

            for(auto& shaderStage : shaderStages){
                vkDestroyShaderModule(vkDevice, shaderStage.module, nullptr);
            }
        }

    }
}
