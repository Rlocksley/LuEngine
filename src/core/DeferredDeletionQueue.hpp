#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include <array>
#include <functional>
#include <vector>

namespace Lu {
    namespace Core {

        // Per-RenderScene deferred Vulkan resource destruction queue.
        // Enqueued callbacks (destroying VkPipeline, Texture, VkBuffer, etc.) are only executed
        // after `command[frameIndex].waitForFence()` guarantees no in-flight GPU submission can
        // still reference those resources.
        class DeferredDeletionQueue {
        public:
            DeferredDeletionQueue() = default;
            ~DeferredDeletionQueue() {
                flushAll();
            }

            DeferredDeletionQueue(const DeferredDeletionQueue&) = delete;
            DeferredDeletionQueue& operator=(const DeferredDeletionQueue&) = delete;

            void enqueue(const uint32_t frameIndex, std::function<void()> fn) {
                LU_ASSERT(frameIndex < MAX_FRAMES_IN_FLIGHT,
                    "DeferredDeletionQueue", "enqueue", "frameIndex out of range.")
                if (fn) {
                    queues[frameIndex].push_back(std::move(fn));
                }
            }

            void flush(const uint32_t frameIndex) {
                LU_ASSERT(frameIndex < MAX_FRAMES_IN_FLIGHT,
                    "DeferredDeletionQueue", "flush", "frameIndex out of range.")
                auto& q = queues[frameIndex];
                if (q.empty()) return;
                std::vector<std::function<void()>> batch;
                batch.swap(q);
                for (auto& fn : batch) {
                    if (fn) fn();
                }
            }

            // Call only after vkDeviceWaitIdle (e.g., Renderer/RenderScene destruction).
            void flushAll() {
                for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
                    flush(i);
                }
            }

        private:
            std::array<std::vector<std::function<void()>>, MAX_FRAMES_IN_FLIGHT> queues;
        };

    } // namespace Core
} // namespace Lu
