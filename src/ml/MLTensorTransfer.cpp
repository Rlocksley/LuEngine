#include "MLTensorTransfer.hpp"

#include <cstring>

namespace Lu::ML {

    static constexpr VkDeviceSize alignUp(VkDeviceSize value, VkDeviceSize alignment) noexcept {
        return (alignment <= 1) ? value : ((value + alignment - 1) & ~(alignment - 1));
    }

    // =========================================================================
    // TimelineSemaphore
    // =========================================================================

    TimelineSemaphore::TimelineSemaphore(uint64_t initialValue) {
        VkSemaphoreTypeCreateInfo typeInfo{};
        typeInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        typeInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        typeInfo.initialValue = initialValue;

        VkSemaphoreCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        createInfo.pNext = &typeInfo;

        LU_CHECK_VULKAN(
            vkCreateSemaphore(Core::vkDevice, &createInfo, nullptr, &semaphore_),
            "TimelineSemaphore", "vkCreateSemaphore");
    }

    TimelineSemaphore::~TimelineSemaphore() {
        destroy();
    }

    TimelineSemaphore::TimelineSemaphore(TimelineSemaphore&& other) noexcept
        : semaphore_(other.semaphore_) {
        other.semaphore_ = VK_NULL_HANDLE;
    }

    TimelineSemaphore& TimelineSemaphore::operator=(TimelineSemaphore&& other) noexcept {
        if (this != &other) {
            destroy();
            semaphore_ = other.semaphore_;
            other.semaphore_ = VK_NULL_HANDLE;
        }
        return *this;
    }

    void TimelineSemaphore::destroy() {
        if (semaphore_ != VK_NULL_HANDLE) {
            if (Core::vkDevice != VK_NULL_HANDLE) {
                vkDestroySemaphore(Core::vkDevice, semaphore_, nullptr);
            }
            semaphore_ = VK_NULL_HANDLE;
        }
    }

    uint64_t TimelineSemaphore::currentValue() const {
        uint64_t val = 0;
        LU_CHECK_VULKAN(
            vkGetSemaphoreCounterValue(Core::vkDevice, semaphore_, &val),
            "TimelineSemaphore", "vkGetSemaphoreCounterValue");
        return val;
    }

    bool TimelineSemaphore::wait(uint64_t value, uint64_t timeoutNs) const {
        VkSemaphoreWaitInfo waitInfo{};
        waitInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
        waitInfo.semaphoreCount = 1;
        waitInfo.pSemaphores = &semaphore_;
        waitInfo.pValues = &value;
        const VkResult res = vkWaitSemaphores(Core::vkDevice, &waitInfo, timeoutNs);
        if (res == VK_TIMEOUT) return false;
        LU_CHECK_VULKAN(res, "TimelineSemaphore", "vkWaitSemaphores");
        return true;
    }

    void TimelineSemaphore::signalHost(uint64_t value) const {
        VkSemaphoreSignalInfo signalInfo{};
        signalInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
        signalInfo.semaphore = semaphore_;
        signalInfo.value = value;
        LU_CHECK_VULKAN(
            vkSignalSemaphore(Core::vkDevice, &signalInfo),
            "TimelineSemaphore", "vkSignalSemaphore");
    }

    // =========================================================================
    // StagingRing
    // =========================================================================

    StagingRing::StagingRing(VkDeviceSize bytesPerFrame)
        : bytesPerFrame_(bytesPerFrame) {
        LU_ASSERT(bytesPerFrame_ > 0, "StagingRing", "StagingRing", "bytesPerFrame must be > 0.");

        for (auto& slot : slots_) {
            VkBufferCreateInfo bufInfo{};
            bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bufInfo.size = bytesPerFrame_;
            bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

            VmaAllocationCreateInfo allocInfo{};
            allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            allocInfo.flags =
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT;

            VmaAllocationInfo outInfo{};
            LU_CHECK_VULKAN(
                vmaCreateBuffer(Core::vmaAllocator, &bufInfo, &allocInfo,
                                &slot.buffer, &slot.allocation, &outInfo),
                "StagingRing", "vmaCreateBuffer");
            slot.mapped = outInfo.pMappedData;
            slot.head = 0;
        }
    }

    StagingRing::~StagingRing() {
        destroy();
    }

    StagingRing::StagingRing(StagingRing&& other) noexcept
        : slots_(other.slots_), bytesPerFrame_(other.bytesPerFrame_) {
        for (auto& s : other.slots_) {
            s = {};
        }
        other.bytesPerFrame_ = 0;
    }

    StagingRing& StagingRing::operator=(StagingRing&& other) noexcept {
        if (this != &other) {
            destroy();
            slots_ = other.slots_;
            bytesPerFrame_ = other.bytesPerFrame_;
            for (auto& s : other.slots_) {
                s = {};
            }
            other.bytesPerFrame_ = 0;
        }
        return *this;
    }

    void StagingRing::destroy() {
        for (auto& slot : slots_) {
            if (slot.buffer != VK_NULL_HANDLE && slot.allocation != nullptr) {
                vmaDestroyBuffer(Core::vmaAllocator, slot.buffer, slot.allocation);
            }
            slot = {};
        }
        bytesPerFrame_ = 0;
    }

    void StagingRing::beginFrame(uint32_t frameIndex) {
        LU_ASSERT(frameIndex < Core::MAX_FRAMES_IN_FLIGHT, "StagingRing", "beginFrame", "frameIndex out of range.");
        slots_[frameIndex].head = 0;
    }

    StagingRing::Allocation StagingRing::allocate(uint32_t frameIndex, VkDeviceSize size, VkDeviceSize alignment) {
        LU_ASSERT(frameIndex < Core::MAX_FRAMES_IN_FLIGHT, "StagingRing", "allocate", "frameIndex out of range.");
        auto& slot = slots_[frameIndex];
        const VkDeviceSize alignedOffset = alignUp(slot.head, alignment);
        LU_ASSERT(alignedOffset + size <= bytesPerFrame_,
            "StagingRing", "allocate", "StagingRing per-frame capacity exceeded.");
        slot.head = alignedOffset + size;

        Allocation alloc{};
        alloc.buffer = slot.buffer;
        alloc.offset = alignedOffset;
        alloc.mappedPtr = static_cast<uint8_t*>(slot.mapped) + alignedOffset;
        alloc.size = size;
        return alloc;
    }

    void StagingRing::uploadToBuffer(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        const void* srcData,
        VkDeviceSize byteSize,
        BufferTensor& dst,
        VkDeviceSize dstOffset,
        bool emitBarrier) {
        LU_ASSERT(dstOffset + byteSize <= dst.byteSize(),
            "StagingRing", "uploadToBuffer", "Upload exceeds BufferTensor size.");

        const Allocation alloc = allocate(frameIndex, byteSize, 16);
        std::memcpy(alloc.mappedPtr, srcData, static_cast<size_t>(byteSize));
        vmaFlushAllocation(Core::vmaAllocator, slots_[frameIndex].allocation, alloc.offset, byteSize);

        VkBufferCopy copy{};
        copy.srcOffset = alloc.offset;
        copy.dstOffset = dstOffset;
        copy.size = byteSize;
        vkCmdCopyBuffer(cmd, alloc.buffer, dst.vkBuffer(), 1, &copy);

        if (emitBarrier) {
            VkBufferMemoryBarrier2 barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = dst.vkBuffer();
            barrier.offset = dstOffset;
            barrier.size = byteSize;

            VkDependencyInfo dep{};
            dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dep.bufferMemoryBarrierCount = 1;
            dep.pBufferMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(cmd, &dep);
        }
    }

    void StagingRing::uploadToImage2D(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        const void* srcData,
        VkDeviceSize byteSize,
        ImageTensor& dst,
        VkImageLayout finalLayout) {
        const Allocation alloc = allocate(frameIndex, byteSize, 16);
        std::memcpy(alloc.mappedPtr, srcData, static_cast<size_t>(byteSize));
        vmaFlushAllocation(Core::vmaAllocator, slots_[frameIndex].allocation, alloc.offset, byteSize);

        dst.recordLayoutTransition(
            cmd,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT);

        VkBufferImageCopy region{};
        region.bufferOffset = alloc.offset;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, dst.arrayLayers()};
        region.imageExtent = dst.extent();
        vkCmdCopyBufferToImage(cmd, alloc.buffer, dst.vkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        const VkPipelineStageFlags2 dstStage =
            (finalLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                : VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        const VkAccessFlags2 dstAccess =
            (finalLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT
                : (VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

        dst.recordLayoutTransition(
            cmd, finalLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            dstStage, dstAccess);
    }

    // =========================================================================
    // ReadbackRing
    // =========================================================================

    ReadbackRing::ReadbackRing(VkDeviceSize bytesPerFrame)
        : bytesPerFrame_(bytesPerFrame) {
        LU_ASSERT(bytesPerFrame_ > 0, "ReadbackRing", "ReadbackRing", "bytesPerFrame must be > 0.");

        for (auto& slot : slots_) {
            VkBufferCreateInfo bufInfo{};
            bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bufInfo.size = bytesPerFrame_;
            bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

            VmaAllocationCreateInfo allocInfo{};
            allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            allocInfo.flags =
                VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT;

            VmaAllocationInfo outInfo{};
            LU_CHECK_VULKAN(
                vmaCreateBuffer(Core::vmaAllocator, &bufInfo, &allocInfo,
                                &slot.buffer, &slot.allocation, &outInfo),
                "ReadbackRing", "vmaCreateBuffer");
            slot.mapped = outInfo.pMappedData;
            slot.head = 0;
        }
    }

    ReadbackRing::~ReadbackRing() {
        destroy();
    }

    ReadbackRing::ReadbackRing(ReadbackRing&& other) noexcept
        : slots_(other.slots_), bytesPerFrame_(other.bytesPerFrame_) {
        for (auto& s : other.slots_) {
            s = {};
        }
        other.bytesPerFrame_ = 0;
    }

    ReadbackRing& ReadbackRing::operator=(ReadbackRing&& other) noexcept {
        if (this != &other) {
            destroy();
            slots_ = other.slots_;
            bytesPerFrame_ = other.bytesPerFrame_;
            for (auto& s : other.slots_) {
                s = {};
            }
            other.bytesPerFrame_ = 0;
        }
        return *this;
    }

    void ReadbackRing::destroy() {
        for (auto& slot : slots_) {
            if (slot.buffer != VK_NULL_HANDLE && slot.allocation != nullptr) {
                vmaDestroyBuffer(Core::vmaAllocator, slot.buffer, slot.allocation);
            }
            slot = {};
        }
        bytesPerFrame_ = 0;
    }

    void ReadbackRing::beginFrame(uint32_t frameIndex) {
        LU_ASSERT(frameIndex < Core::MAX_FRAMES_IN_FLIGHT, "ReadbackRing", "beginFrame", "frameIndex out of range.");
        slots_[frameIndex].head = 0;
    }

    ReadbackRing::Ticket ReadbackRing::recordReadback(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        const BufferTensor& src,
        VkDeviceSize srcOffset,
        VkDeviceSize byteSize,
        uint64_t sequence) {
        LU_ASSERT(frameIndex < Core::MAX_FRAMES_IN_FLIGHT, "ReadbackRing", "recordReadback", "frameIndex out of range.");
        LU_ASSERT(srcOffset + byteSize <= src.byteSize(), "ReadbackRing", "recordReadback", "Readback out of bounds.");

        auto& slot = slots_[frameIndex];
        const VkDeviceSize alignedOffset = alignUp(slot.head, 16);
        LU_ASSERT(alignedOffset + byteSize <= bytesPerFrame_,
            "ReadbackRing", "recordReadback", "ReadbackRing per-frame capacity exceeded.");
        slot.head = alignedOffset + byteSize;

        VkBufferMemoryBarrier2 preBarrier{};
        preBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
        preBarrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        preBarrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
        preBarrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        preBarrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
        preBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        preBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        preBarrier.buffer = src.vkBuffer();
        preBarrier.offset = srcOffset;
        preBarrier.size = byteSize;

        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.bufferMemoryBarrierCount = 1;
        dep.pBufferMemoryBarriers = &preBarrier;
        vkCmdPipelineBarrier2(cmd, &dep);

        VkBufferCopy copy{};
        copy.srcOffset = srcOffset;
        copy.dstOffset = alignedOffset;
        copy.size = byteSize;
        vkCmdCopyBuffer(cmd, src.vkBuffer(), slot.buffer, 1, &copy);

        VkBufferMemoryBarrier2 postBarrier{};
        postBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
        postBarrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        postBarrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        postBarrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        postBarrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        postBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        postBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        postBarrier.buffer = slot.buffer;
        postBarrier.offset = alignedOffset;
        postBarrier.size = byteSize;

        VkDependencyInfo postDep{};
        postDep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        postDep.bufferMemoryBarrierCount = 1;
        postDep.pBufferMemoryBarriers = &postBarrier;
        vkCmdPipelineBarrier2(cmd, &postDep);

        return Ticket{frameIndex, alignedOffset, byteSize, sequence};
    }

    void ReadbackRing::readBytes(const Ticket& ticket, void* dst) const {
        LU_ASSERT(ticket.valid() && ticket.frameIndex < Core::MAX_FRAMES_IN_FLIGHT,
            "ReadbackRing", "readBytes", "Invalid ReadbackRing ticket.");
        const auto& slot = slots_[ticket.frameIndex];
        vmaInvalidateAllocation(Core::vmaAllocator, slot.allocation, ticket.offset, ticket.size);
        const uint8_t* srcPtr = static_cast<const uint8_t*>(slot.mapped) + ticket.offset;
        std::memcpy(dst, srcPtr, static_cast<size_t>(ticket.size));
    }

} // namespace Lu::ML
