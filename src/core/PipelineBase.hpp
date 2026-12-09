#pragma once
#include "Global.hpp"
#include "Device.hpp"

namespace Lu {
    namespace Core {
        class PipelineBase {
        public:
        PipelineBase() = default;
        virtual ~PipelineBase() {
            destroy();
        }

        void destroy(){
            if(pipeline != VK_NULL_HANDLE){
                vkDestroyPipeline(vkDevice, pipeline, nullptr);
                pipeline = VK_NULL_HANDLE;
            }
        }

        // Detaches the VkPipeline handle so its destruction can be deferred until GPU fences complete.
        VkPipeline detach() {
            VkPipeline handle = pipeline;
            pipeline = VK_NULL_HANDLE;
            return handle;
        }

        const VkPipeline& getVkPipeline() const { return pipeline; }

        protected:
            VkPipeline pipeline{VK_NULL_HANDLE};
        };
    }
}