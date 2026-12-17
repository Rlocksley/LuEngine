#pragma once

#include "MLTensor.hpp"
#include "Constant.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace Lu::ML {

    // Vulkan 1.2 Timeline Semaphore wrapper for non-blocking GPU completion tracking.
    class TimelineSemaphore {
    public:
        TimelineSemaphore() = default;
        explicit TimelineSemaphore(uint64_t initialValue);
        ~TimelineSemaphore();

        TimelineSemaphore(const TimelineSemaphore&) = delete;
        TimelineSemaphore& operator=(const TimelineSemaphore&) = delete;
        TimelineSemaphore(TimelineSemaphore&& other) noexcept;
        TimelineSemaphore& operator=(TimelineSemaphore&& other) noexcept;

        void destroy();

        uint64_t currentValue() const;
        bool wait(uint64_t value, uint64_t timeoutNs = UINT64_MAX) const;
        void signalHost(uint64_t value) const;

        VkSemaphore handle() const noexcept { return semaphore_; }
        bool valid() const noexcept { return semaphore_ != VK_NULL_HANDLE; }

    private:
        VkSemaphore semaphore_{VK_NULL_HANDLE};
    };

    // Per-frame-in-flight persistently mapped CPU->GPU staging ring buffer.
    class StagingRing {
    public:
        struct Allocation {
            VkBuffer buffer{VK_NULL_HANDLE};
            VkDeviceSize offset{0};
            void* mappedPtr{nullptr};
            VkDeviceSize size{0};
        };

        StagingRing() = default;
        explicit StagingRing(VkDeviceSize bytesPerFrame);
        ~StagingRing();

        StagingRing(const StagingRing&) = delete;
        StagingRing& operator=(const StagingRing&) = delete;
        StagingRing(StagingRing&& other) noexcept;
        StagingRing& operator=(StagingRing&& other) noexcept;

        void destroy();

        // Resets the bump allocator for this frame slot (call after frame fence has been waited on).
        void beginFrame(uint32_t frameIndex);

        Allocation allocate(uint32_t frameIndex, VkDeviceSize size, VkDeviceSize alignment = 16);

        // Copies CPU bytes into staging and records vkCmdCopyBuffer + sync2 transfer->compute barrier.
        void uploadToBuffer(
            VkCommandBuffer cmd,
            uint32_t frameIndex,
            const void* srcData,
            VkDeviceSize byteSize,
            BufferTensor& dst,
            VkDeviceSize dstOffset = 0,
            bool emitBarrier = true);

        // Copies CPU bytes into staging, transitions dst to TRANSFER_DST_OPTIMAL, copies, and optionally
        // transitions dst to finalLayout (e.g., VK_IMAGE_LAYOUT_GENERAL).
        void uploadToImage2D(
            VkCommandBuffer cmd,
            uint32_t frameIndex,
            const void* srcData,
            VkDeviceSize byteSize,
            ImageTensor& dst,
            VkImageLayout finalLayout = VK_IMAGE_LAYOUT_GENERAL);

        bool valid() const noexcept { return bytesPerFrame_ > 0; }

    private:
        struct FrameSlot {
            VkBuffer buffer{VK_NULL_HANDLE};
            VmaAllocation allocation{nullptr};
            void* mapped{nullptr};
            VkDeviceSize head{0};
        };

        std::array<FrameSlot, Core::MAX_FRAMES_IN_FLIGHT> slots_{};
        VkDeviceSize bytesPerFrame_{0};
    };

    // Per-frame-in-flight persistently mapped GPU->CPU readback ring buffer.
    class ReadbackRing {
    public:
        struct Ticket {
            uint32_t frameIndex{0};
            VkDeviceSize offset{0};
            VkDeviceSize size{0};
            uint64_t sequence{0};
            bool valid() const noexcept { return size > 0; }
        };

        ReadbackRing() = default;
        explicit ReadbackRing(VkDeviceSize bytesPerFrame);
        ~ReadbackRing();

        ReadbackRing(const ReadbackRing&) = delete;
        ReadbackRing& operator=(const ReadbackRing&) = delete;
        ReadbackRing(ReadbackRing&& other) noexcept;
        ReadbackRing& operator=(ReadbackRing&& other) noexcept;

        void destroy();

        // Resets the bump allocator for this frame slot (call after frame fence has been waited on).
        void beginFrame(uint32_t frameIndex);

        // Records a sync2 compute->transfer barrier + vkCmdCopyBuffer into the host-visible readback ring.
        Ticket recordReadback(
            VkCommandBuffer cmd,
            uint32_t frameIndex,
            const BufferTensor& src,
            VkDeviceSize srcOffset,
            VkDeviceSize byteSize,
            uint64_t sequence);

        // Non-blocking read of a previously recorded ticket once its frame/timeline has completed.
        void readBytes(const Ticket& ticket, void* dst) const;

        template<typename T>
        void readTyped(const Ticket& ticket, T* dst, size_t count) const {
            LU_ASSERT(count * sizeof(T) <= ticket.size,
                "ReadbackRing", "readTyped", "Requested count exceeds ticket byte size.");
            readBytes(ticket, dst);
        }

        bool valid() const noexcept { return bytesPerFrame_ > 0; }

    private:
        struct FrameSlot {
            VkBuffer buffer{VK_NULL_HANDLE};
            VmaAllocation allocation{nullptr};
            void* mapped{nullptr};
            VkDeviceSize head{0};
        };

        std::array<FrameSlot, Core::MAX_FRAMES_IN_FLIGHT> slots_{};
        VkDeviceSize bytesPerFrame_{0};
    };

} // namespace Lu::ML
