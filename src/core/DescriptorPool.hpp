#pragma once

#include "Global.hpp"

namespace Lu
{
    namespace Core
    {
        inline uint32_t maxNumberUniformBuffers{20000};
        inline uint32_t maxNumberStorageBuffers{20000};
        inline uint32_t maxNumberCombinedImageSamplers{20000};
        inline uint32_t maxNumberStorageImages{4096};
        inline uint32_t maxNumberDescriptorSets{20000};
        
        inline VkDescriptorPool vkDescriptorPool;
        inline thread_local VkDescriptorPool gActiveDescriptorPool{VK_NULL_HANDLE};

        void createDescriptorPool();
        void destroyDescriptorPool();

        // Dedicated RAII VkDescriptorPool owned by a single RenderScene so concurrent
        // render threads never contend on descriptor set allocation/freeing.
        class SceneDescriptorPool {
        public:
            SceneDescriptorPool(uint32_t maxSets, uint32_t maxUniforms,
                                uint32_t maxStorages, uint32_t maxSamplers,
                                uint32_t maxStorageImages = 1024);
            ~SceneDescriptorPool();

            SceneDescriptorPool(const SceneDescriptorPool&) = delete;
            SceneDescriptorPool& operator=(const SceneDescriptorPool&) = delete;

            VkDescriptorPool get() const { return pool; }

        private:
            VkDescriptorPool pool{VK_NULL_HANDLE};
        };

        // RAII guard binding a SceneDescriptorPool as the active thread-local pool during
        // RenderScene construction so all packages allocate their DescriptorSets from it.
        class ScopedDescriptorPool {
        public:
            explicit ScopedDescriptorPool(VkDescriptorPool newPool)
                : previous(gActiveDescriptorPool) {
                gActiveDescriptorPool = newPool;
            }
            ~ScopedDescriptorPool() {
                gActiveDescriptorPool = previous;
            }
            ScopedDescriptorPool(const ScopedDescriptorPool&) = delete;
            ScopedDescriptorPool& operator=(const ScopedDescriptorPool&) = delete;
        private:
            VkDescriptorPool previous{VK_NULL_HANDLE};
        };
    }
}