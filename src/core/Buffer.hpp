#pragma once

#include "Global.hpp"
#include "Allocator.hpp"
#include "Command.hpp"
#include "Constant.hpp"
#include <utility>

namespace Lu
{
    namespace Core
    {
        
        template<typename T>
        struct Buffer
        {
            uint32_t size{0};
            VkBufferUsageFlags usage{0};
            VkBuffer vkBuffer{nullptr};
            VmaAllocation vmaAllocation{nullptr};
            VmaAllocationInfo vmaAllocationInfo{};
            VkDeviceAddress address{0};

            explicit Buffer(uint32_t size, VkBufferUsageFlags usage, const void* pNext = nullptr):
            size(size),
            usage(usage)
            {                
                VkBufferCreateInfo createInfo{};
                createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
                createInfo.pNext = pNext;
                createInfo.size = sizeof(T) * size;
                createInfo.usage = usage;
                createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

                VmaAllocationCreateInfo allocInfo{};
                allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

                LU_CHECK_VULKAN

                (vmaCreateBuffer
                (vmaAllocator,
                &createInfo,
                &allocInfo,
                &vkBuffer,
                &vmaAllocation,
                &vmaAllocationInfo),
                "createBuffer",
                "vmaCreateBuffer")

                if(usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT){
                    VkBufferDeviceAddressInfo addressInfo{};
                    addressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
                    addressInfo.buffer = vkBuffer;
                    address = vkGetBufferDeviceAddress(vkDevice, &addressInfo);
                    LU_ASSERT(address != 0, "Buffer", "Buffer", "Failed to get buffer device address.");
                }
            }

            ~Buffer(){
                if(vkBuffer != nullptr && vmaAllocation != nullptr){
                    vmaDestroyBuffer(vmaAllocator, vkBuffer, vmaAllocation);
                }
            }

            Buffer(const Buffer&) = delete;
            Buffer& operator=(const Buffer&) = delete;

            Buffer(Buffer&& other) noexcept :
                size(other.size),
                usage(other.usage),
                vkBuffer(other.vkBuffer),
                vmaAllocation(other.vmaAllocation),
                vmaAllocationInfo(other.vmaAllocationInfo),
                address(other.address){
                other.vkBuffer = nullptr;
                other.vmaAllocation = nullptr;
                other.address = 0;
            }

            Buffer& operator=(Buffer&& other) noexcept{
                if(this != &other){
                    if(vkBuffer != nullptr && vmaAllocation != nullptr){
                        vmaDestroyBuffer(vmaAllocator, vkBuffer, vmaAllocation);
                    }
                    size = other.size;
                    usage = other.usage;
                    vkBuffer = other.vkBuffer;
                    vmaAllocation = other.vmaAllocation;
                    vmaAllocationInfo = other.vmaAllocationInfo;
                    address = other.address;
                    other.vkBuffer = nullptr;
                    other.vmaAllocation = nullptr;
                    other.address = 0;
                }
                return *this;
            }
       };

        template<typename T>
        struct BufferRanges : public Buffer<T>
        {
            struct Range {
                uint32_t offset;
                uint32_t size;
            };

            uint32_t currentTop{0};
            std::vector<Range> freeRanges;

            explicit BufferRanges(uint32_t size, VkBufferUsageFlags usage)
                : Buffer<T>(size, usage) {}

            Range allocate(uint32_t count){
                LU_ASSERT(count > 0, "BufferRanges", "allocate", "Range size must be greater than zero.")

                for(size_t i = 0; i < freeRanges.size(); ++i){
                    if(freeRanges[i].size < count){
                        continue;
                    }

                    const Range result{freeRanges[i].offset, count};
                    if(freeRanges[i].size == count){
                        freeRanges.erase(freeRanges.begin() + static_cast<ptrdiff_t>(i));
                    } else {
                        freeRanges[i].offset += count;
                        freeRanges[i].size -= count;
                    }
                    return result;
                }

                LU_ASSERT(currentTop <= this->size && count <= this->size - currentTop,
                    "BufferRanges", "allocate", "Buffer range capacity exceeded.")
                const Range result{currentTop, count};
                currentTop += count;
                return result;
            }

            void free(Range range){
                LU_ASSERT(range.size > 0 && range.offset <= this->size &&
                    range.size <= this->size - range.offset,
                    "BufferRanges", "free", "Invalid buffer range.")

                freeRanges.push_back(range);
                std::sort(freeRanges.begin(), freeRanges.end(),
                    [](const Range& left, const Range& right){ return left.offset < right.offset; });

                std::vector<Range> merged;
                merged.reserve(freeRanges.size());
                for(const Range candidate : freeRanges){
                    if(!merged.empty() &&
                        merged.back().offset + merged.back().size == candidate.offset){
                        merged.back().size += candidate.size;
                    } else {
                        merged.push_back(candidate);
                    }
                }
                freeRanges = std::move(merged);
            }
        };

       

        template<typename T>
        struct BufferInterface
        {
            uint32_t size{0};
            VkBufferUsageFlags usage{0};
            VkBuffer vkBuffer{nullptr};
            VmaAllocation vmaAllocation{nullptr};
            VmaAllocationInfo vmaAllocationInfo{};
            T* pMemory{nullptr};

            explicit BufferInterface(uint32_t size, VkBufferUsageFlags usage):
            size(size),
            usage(usage)
            {
                VkBufferCreateInfo createInfo{};
                createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
                createInfo.size = sizeof(T) * size;
                createInfo.usage = usage;
                createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

                VmaAllocationCreateInfo allocInfo{};
                allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
                allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                                  VMA_ALLOCATION_CREATE_MAPPED_BIT;
                allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

                LU_CHECK_VULKAN
                (vmaCreateBuffer
                (vmaAllocator,
                &createInfo,
                &allocInfo,
                &vkBuffer,
                &vmaAllocation,
                &vmaAllocationInfo),
                "BufferInterface",
                "vmaCreateBuffer")

                pMemory = static_cast<T*>(vmaAllocationInfo.pMappedData);
            }

            ~BufferInterface(){
                if(vkBuffer != nullptr && vmaAllocation != nullptr){
                    vmaDestroyBuffer(vmaAllocator, vkBuffer, vmaAllocation);
                }
            }

            BufferInterface(const BufferInterface&) = delete;
            BufferInterface& operator=(const BufferInterface&) = delete;

            BufferInterface(BufferInterface&& other) noexcept :
                size(other.size),
                usage(other.usage),
                vkBuffer(other.vkBuffer),
                vmaAllocation(other.vmaAllocation),
                vmaAllocationInfo(other.vmaAllocationInfo),
                pMemory(other.pMemory){
                other.vkBuffer = nullptr;
                other.vmaAllocation = nullptr;
                other.pMemory = nullptr;
            }

            BufferInterface& operator=(BufferInterface&& other) noexcept{
                if(this != &other){
                    if(vkBuffer != nullptr && vmaAllocation != nullptr){
                        vmaDestroyBuffer(vmaAllocator, vkBuffer, vmaAllocation);
                    }
                    size = other.size;
                    usage = other.usage;
                    vkBuffer = other.vkBuffer;
                    vmaAllocation = other.vmaAllocation;
                    vmaAllocationInfo = other.vmaAllocationInfo;
                    pMemory = other.pMemory;
                    other.vkBuffer = nullptr;
                    other.vmaAllocation = nullptr;
                    other.pMemory = nullptr;
                }
                return *this;
            }

            template<typename Cmd>
            void recordCopyTo(const Buffer<T>& buffer, uint32_t copySize, const Cmd& command,
                uint32_t sourceOffset = 0, uint32_t destinationOffset = 0){
                VkBufferCopy copyRegion{};
                copyRegion.srcOffset = sizeof(T) * sourceOffset;
                copyRegion.dstOffset = sizeof(T) * destinationOffset;
                copyRegion.size = sizeof(T) * copySize;
                vkCmdCopyBuffer(
                    command.vkCommandBuffer,
                    vkBuffer,
                    buffer.vkBuffer,
                    1,
                    &copyRegion
                );
            }

            template<typename Cmd>
            void recordCopyFrom(const Buffer<T>& buffer, uint32_t copySize, const Cmd& command){
                VkBufferCopy copyRegion{};
                copyRegion.size = sizeof(T) * copySize;
                vkCmdCopyBuffer(
                    command.vkCommandBuffer,
                    buffer.vkBuffer,
                    vkBuffer,
                    1,
                    &copyRegion
                );
            }
        };

        class IBufferResource {
        public:
            virtual ~IBufferResource() = default;
            virtual VkBuffer getVkBuffer(uint32_t frameIndex) const = 0;
            virtual VkBufferUsageFlags getVkBufferUsage() const = 0;
        };

        template<typename T>
        class BufferGpu final : public IBufferResource {
        public:
            explicit BufferGpu(uint32_t size, VkBufferUsageFlags usage, const void* pNext = nullptr,
                               uint32_t bufferCount = MAX_FRAMES_IN_FLIGHT)
                : buffers(makeBuffers(size, usage, pNext, bufferCount)) {}

            BufferGpu(const BufferGpu&) = delete;
            BufferGpu& operator=(const BufferGpu&) = delete;
            BufferGpu(BufferGpu&&) noexcept = default;
            BufferGpu& operator=(BufferGpu&&) noexcept = default;

            VkBuffer getVkBuffer(uint32_t frameIndex) const override {
                return buffers[frameIndex % buffers.size()].vkBuffer;
            }
            VkBufferUsageFlags getVkBufferUsage() const override { return buffers[0].usage; }

            VkDeviceAddress getVkDeviceAddress(uint32_t frameIndex) const {
                return buffers[frameIndex % buffers.size()].address;
            }
            
            uint32_t getSize() const { return buffers[0].size; }
            uint32_t getBufferCount() const { return static_cast<uint32_t>(buffers.size()); }

        private:
            static std::vector<Buffer<T>> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage,
                const void* pNext,
                uint32_t bufferCount
                ) {
                const uint32_t count = std::max(1u, bufferCount);
                std::vector<Buffer<T>> buffers;
                buffers.reserve(count);
                for(uint32_t frame = 0; frame < count; ++frame){
                    buffers.emplace_back(size, usage, pNext);
                }
                return buffers;
            }

            std::vector<Buffer<T>> buffers;
        };

        template<typename T>
        class BufferGpuIndexed final : public IBufferResource {
        public:
                        explicit BufferGpuIndexed(uint32_t size, VkBufferUsageFlags usage)
                                : uploadBuffer(1, VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                                  buffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                                  capacity(size) {}

            BufferGpuIndexed(const BufferGpuIndexed&) = delete;
            BufferGpuIndexed& operator=(const BufferGpuIndexed&) = delete;

            VkBuffer getVkBuffer(uint32_t) const override { return buffer.vkBuffer; }
            VkBufferUsageFlags getVkBufferUsage() const override { return buffer.usage; }

            uint32_t allocate(){
                if (!freeIndices.empty()) {
                    const uint32_t index = freeIndices.back();
                    freeIndices.pop_back();
                    return index;
                }
                LU_ASSERT(nextIndex < capacity, "BufferGpuIndexed", "allocate", "Indexed buffer capacity exceeded.")
                return nextIndex++;
            }

            void free(uint32_t index) {
                LU_ASSERT(index < nextIndex, "BufferGpuIndexed", "free", "Index out of range.")
                freeIndices.push_back(index);
            }

            template<typename Cmd>
            void upload(uint32_t index, const T& value, const Cmd& command) {
                LU_ASSERT(index < capacity, "IndexedPerFrameGpuBuffer", "upload", "Index exceeds buffer capacity.")
                std::memcpy(uploadBuffer.pMemory, &value, sizeof(T));
                VkBufferCopy copy{};
                copy.srcOffset = 0;
                copy.dstOffset = static_cast<VkDeviceSize>(index) * sizeof(T);
                copy.size = sizeof(T);
                vkCmdCopyBuffer(command.vkCommandBuffer, uploadBuffer.vkBuffer, buffer.vkBuffer, 1, &copy);
            }

            template<typename Cmd>
            void recordCopyFrom(const BufferInterface<T>& source, uint32_t sourceOffset,
                uint32_t index, uint32_t count, const Cmd& command) {
                LU_ASSERT(count > 0 && sourceOffset <= source.size &&
                    count <= source.size - sourceOffset &&
                    index <= capacity && count <= capacity - index,
                    "BufferGpuIndexed", "recordCopyFrom", "Copy range exceeds buffer capacity.")
                VkBufferCopy copy{};
                copy.srcOffset = static_cast<VkDeviceSize>(sourceOffset) * sizeof(T);
                copy.dstOffset = static_cast<VkDeviceSize>(index) * sizeof(T);
                copy.size = static_cast<VkDeviceSize>(count) * sizeof(T);
                vkCmdCopyBuffer(command.vkCommandBuffer, source.vkBuffer, buffer.vkBuffer, 1, &copy);
            }

        private:
            static std::vector<Buffer<T>> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage
                ) {
                std::vector<Buffer<T>> buffers;
                buffers.reserve(MAX_FRAMES_IN_FLIGHT);
                for(uint32_t frame = 0; frame < MAX_FRAMES_IN_FLIGHT; ++frame){
                    buffers.emplace_back(size, usage);
                }
                return buffers;
            }

            Buffer<T> buffer;
            BufferInterface<T> uploadBuffer;
            uint32_t capacity;
            uint32_t nextIndex{0};
            std::vector<uint32_t> freeIndices;
        };

        template<typename T>
        struct DualBuffer : public IBufferResource{
            std::array<uint32_t, MAX_FRAMES_IN_FLIGHT> sizeCpuCount{};
            std::array<uint32_t, MAX_FRAMES_IN_FLIGHT> sizeGpuCount{};
            std::array<std::vector<T>, MAX_FRAMES_IN_FLIGHT> bufferCpu;
            std::array<BufferInterface<T>, MAX_FRAMES_IN_FLIGHT> interface;
            std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> buffer;
            uint32_t capacity;

            explicit DualBuffer(uint32_t size, VkBufferUsageFlags usage) :
                bufferCpu(makeCpuBuffers(size)),
                interface(makeInterfaces(size)),
                buffer(makeBuffers(size, usage)),
                capacity(size){}

        private:
            template<size_t... Frames>
            static std::array<std::vector<T>, MAX_FRAMES_IN_FLIGHT> makeCpuBuffers(
                uint32_t size,
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), std::vector<T>(size))...}};
            }

            static std::array<std::vector<T>, MAX_FRAMES_IN_FLIGHT> makeCpuBuffers(uint32_t size) {
                return makeCpuBuffers(size, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{});
            }

            template<size_t... Frames>
            static std::array<BufferInterface<T>, MAX_FRAMES_IN_FLIGHT> makeInterfaces(
                uint32_t size,
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), BufferInterface<T>(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT))...}};
            }

            static std::array<BufferInterface<T>, MAX_FRAMES_IN_FLIGHT> makeInterfaces(uint32_t size) {
                return makeInterfaces(size, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{});
            }

            template<size_t... Frames>
            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage,
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), Buffer<T>(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT))...}};
            }

            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage) {
                return makeBuffers(size, usage, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{});
            }

        public:

            VkBuffer getVkBuffer(uint32_t frameIndex) const override {return buffer[frameIndex].vkBuffer;}
            VkBufferUsageFlags getVkBufferUsage() const override {return buffer[0].usage;}


            template<typename Cmd>
            void copyToGpu(const uint32_t frameIndex, const Cmd& command){
                copyToInterface(frameIndex);
                interface[frameIndex].recordCopyTo(buffer[frameIndex], sizeGpuCount[frameIndex], command);
            }

            const uint32_t sizeCpu(uint32_t frameIndex){
                return sizeCpuCount[frameIndex];
            }

            const uint32_t sizeGpu(uint32_t frameIndex){
                return sizeGpuCount[frameIndex];
            }

            void clearCpu(const uint32_t frameIndex){
                sizeCpuCount[frameIndex] = 0;
            }

            void push_back(const uint32_t frameIndex, const T& element){
                LU_ASSERT(sizeCpuCount[frameIndex] < capacity, "DualBuffer", "push_back", "sizeCpu overflow")
                bufferCpu[frameIndex][sizeCpuCount[frameIndex]++] = element;
            }

            void push_range_back(const uint32_t frameIndex, const std::vector<T>& elements){
                const uint32_t count = static_cast<uint32_t>(elements.size());
                LU_ASSERT(sizeCpuCount[frameIndex] + count <= capacity, "DualBuffer", "push_range_back", "sizeCpu overflow")
                std::memcpy(bufferCpu[frameIndex].data() + sizeCpuCount[frameIndex], elements.data(), sizeof(T) * count);
                sizeCpuCount[frameIndex] += count;
            }

            private:
            void copyToInterface(const uint32_t frameIndex){
                LU_ASSERT(sizeCpuCount[frameIndex] <= capacity, "DualBuffer", "copyToInterface", "sizeCpu overflow")
                sizeGpuCount[frameIndex] = sizeCpuCount[frameIndex];
                std::memcpy(interface[frameIndex].pMemory, bufferCpu[frameIndex].data(), sizeof(T) * sizeGpuCount[frameIndex]);
                clearCpu(frameIndex);
            }

        };



        // Per-frame staging buffer that the producer writes DIRECTLY into (mapped host memory),
        // followed by one vkCmdCopyBuffer into a device-local buffer. In contrast to DualBuffer
        // there is no intermediate CPU vector, so large per-frame uploads (skeleton poses)
        // need exactly one memcpy.
        template<typename T>
        struct StagedBuffer : public IBufferResource{
            uint32_t capacity;
            std::array<BufferInterface<T>, MAX_FRAMES_IN_FLIGHT> interface;
            std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> buffer;

            explicit StagedBuffer(uint32_t size, VkBufferUsageFlags usage) :
                capacity(size),
                interface(makeInterfaces(size, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{})),
                buffer(makeBuffers(size, usage, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{})){}

            VkBuffer getVkBuffer(uint32_t frameIndex) const override {return buffer[frameIndex].vkBuffer;}
            VkBufferUsageFlags getVkBufferUsage() const override {return buffer[0].usage;}

            T* map(const uint32_t frameIndex) { return interface[frameIndex].pMemory; }

            template<typename Cmd>
            void copyToGpu(const uint32_t frameIndex, const uint32_t count, const Cmd& command){
                LU_ASSERT(count <= capacity, "StagedBuffer", "copyToGpu", "count exceeds capacity")
                if(count == 0) return;
                interface[frameIndex].recordCopyTo(buffer[frameIndex], count, command);
            }

        private:
            template<size_t... Frames>
            static std::array<BufferInterface<T>, MAX_FRAMES_IN_FLIGHT> makeInterfaces(
                uint32_t size, std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), BufferInterface<T>(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT))...}};
            }
            template<size_t... Frames>
            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size, VkBufferUsageFlags usage, std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), Buffer<T>(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT))...}};
            }
        };

        // First-fit allocator for contiguous element ranges inside a buffer of `capacity` elements
        // (same strategy as BufferRanges, but without owning a VkBuffer).
        // Freed ranges are merged with their neighbours; freeing the range at the very top lowers `top`,
        // so `top` is always the exclusive upper bound of every element that is in use.
        struct RangeAllocator {
            struct Range {
                uint32_t offset{0};
                uint32_t size{0};
            };

            uint32_t capacity{0};
            uint32_t top{0};
            std::vector<Range> freeRanges;   // sorted by offset, never adjacent

            explicit RangeAllocator(uint32_t capacity) : capacity(capacity) {}

            Range allocate(uint32_t count){
                LU_ASSERT(count > 0, "RangeAllocator", "allocate", "Range size must be greater than zero.")

                for(size_t i = 0; i < freeRanges.size(); ++i){
                    if(freeRanges[i].size < count){
                        continue;
                    }
                    const Range result{freeRanges[i].offset, count};
                    if(freeRanges[i].size == count){
                        freeRanges.erase(freeRanges.begin() + static_cast<ptrdiff_t>(i));
                    } else {
                        freeRanges[i].offset += count;
                        freeRanges[i].size -= count;
                    }
                    return result;
                }

                LU_ASSERT(top <= capacity && count <= capacity - top,
                    "RangeAllocator", "allocate", "Buffer range capacity exceeded.")
                const Range result{top, count};
                top += count;
                return result;
            }

            void free(const Range range){
                LU_ASSERT(range.size > 0 && range.offset <= capacity && range.size <= capacity - range.offset,
                    "RangeAllocator", "free", "Invalid buffer range.")

                // insert sorted
                auto it = std::lower_bound(freeRanges.begin(), freeRanges.end(), range,
                    [](const Range& left, const Range& right){ return left.offset < right.offset; });
                it = freeRanges.insert(it, range);

                // merge with the successor, then with the predecessor
                if(it + 1 != freeRanges.end() && it->offset + it->size == (it + 1)->offset){
                    it->size += (it + 1)->size;
                    freeRanges.erase(it + 1);
                }
                if(it != freeRanges.begin() && (it - 1)->offset + (it - 1)->size == it->offset){
                    (it - 1)->size += it->size;
                    freeRanges.erase(it);
                }

                // give the top back
                if(!freeRanges.empty() && freeRanges.back().offset + freeRanges.back().size == top){
                    top = freeRanges.back().offset;
                    freeRanges.pop_back();
                }
            }
        };

        // Per-frame-in-flight GPU buffer whose elements are handed out in contiguous ranges
        // (a SlotBuffer hands out single elements, GeometryPackage's BufferRanges is not replicated per frame).
        // Used for the FontBuffer: a Text with n characters allocates a range of n Font structs.
        template<typename T>
        struct RangeBuffer : public IBufferResource{
            using Range = RangeAllocator::Range;

            RangeAllocator allocator;
            std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> buffer;

            explicit RangeBuffer(uint32_t size, VkBufferUsageFlags usage) :
                allocator(size),
                buffer(makeBuffers(size, usage, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{})){}

            VkBuffer getVkBuffer(uint32_t frameIndex) const override {return buffer[frameIndex].vkBuffer;}
            VkBufferUsageFlags getVkBufferUsage() const override {return buffer[0].usage;}

            Range allocate(uint32_t count){ return allocator.allocate(count); }
            void free(const Range range){ allocator.free(range); }

            // exclusive upper bound of all elements in use (dispatch size of the cull shader)
            uint32_t size() const { return allocator.top; }
            uint32_t capacity() const { return allocator.capacity; }

        private:
            template<size_t... Frames>
            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size, VkBufferUsageFlags usage, std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), Buffer<T>(size, usage))...}};
            }
        };

        template<typename T>
        struct SlotBuffer : public IBufferResource{
            uint32_t sizeGpu;
            uint32_t capacity;
            std::vector<uint32_t> freeSlotIndices;
            std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> buffer;

            explicit SlotBuffer(uint32_t size, VkBufferUsageFlags usage) :
                sizeGpu(0),
                capacity(size),
                buffer(makeBuffers(size, usage)){}

        private:
            template<size_t... Frames>
            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage,
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), Buffer<T>(size, usage))...}};
            }

            static std::array<Buffer<T>, MAX_FRAMES_IN_FLIGHT> makeBuffers(
                uint32_t size,
                VkBufferUsageFlags usage) {
                return makeBuffers(size, usage, std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{});
            }

        public:

            VkBuffer getVkBuffer(uint32_t frameIndex) const override {return buffer[frameIndex].vkBuffer;}
            VkBufferUsageFlags getVkBufferUsage() const override {return buffer[0].usage;}

            const uint32_t allocate(){
                uint32_t index;
                if(freeSlotIndices.size() > 0){
                    index = freeSlotIndices.back();
                    freeSlotIndices.pop_back();
                } else {
                    LU_ASSERT(sizeGpu < capacity, "SlotBuffer", "allocate", "Exceeded SlotBufferGPU capacity.")
                    index = sizeGpu++;
                }
                return index;
            }

            void free(const uint32_t index){
                freeSlotIndices.push_back(index);
            }

            const uint32_t size() const {
                return sizeGpu;
            }

        };

        template<typename T>
        struct DualSlotBuffer : public IBufferResource{
            uint32_t sizeGpu;
            uint32_t capacity;
            std::vector<uint32_t> freeSlotIndices;
            BufferInterface<T> interface;
            Buffer<T> buffer;

            DualSlotBuffer(uint32_t size, VkBufferUsageFlags usage) :
                sizeGpu(0),
                capacity(size),
                interface(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                buffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT){}

            VkBuffer getVkBuffer(uint32_t) const override {return buffer.vkBuffer;}
            VkBufferUsageFlags getVkBufferUsage() const override {return buffer.usage;}

            const uint32_t allocate(){
                uint32_t index;
                if(freeSlotIndices.size() > 0){
                    index = freeSlotIndices.back();
                    freeSlotIndices.pop_back();
                } else {
                    LU_ASSERT(sizeGpu < capacity, "DualSlotBuffer", "allocate", "Exceeded SlotBufferGPU capacity.")
                    index = sizeGpu++;
                }
                return index;
            }

            void free(const uint32_t index){
                freeSlotIndices.push_back(index);
            }

            void add(const T& element){
                const auto index = allocate();
                std::memcpy(interface.pMemory + index, &element, sizeof(T));
            }

            uint32_t size(){
                return sizeGpu;
            }

            template<typename Cmd>
            void recordCopyToGpu(const Cmd& command){
                interface.recordCopyTo(buffer, sizeGpu, command);
            }           

        };

        template<typename T>
        class SlotBufferCpu{
        public:
            explicit SlotBufferCpu(uint32_t size) :
                capacity(size),
                buffer(size),
                sizeCpu(0) {}

            explicit SlotBufferCpu() :
            capacity(0),
            buffer(0),
            sizeCpu(0){}

            void add(const T& element){
                const auto index = allocate();
                buffer[index] = std::move(element);
            }

            T& at(const uint32_t index){
                LU_ASSERT(index < sizeCpu && buffer[index] != nullptr, "SlotBufferCpu", "at", "index or slot is invalid.")
                return buffer[index];
            }

            const T& at(const uint32_t index) const {
                LU_ASSERT(index < sizeCpu && buffer[index] != nullptr, "SlotBufferCpu", "at", "index or slot is invalid.")
                return buffer[index];
            }

            void free(const uint32_t index){
                buffer[index] = T{};
                freeSlotIndices.push_back(index);
            }

            uint32_t size() const { return sizeCpu; }

        private:
            uint32_t capacity;
            uint32_t sizeCpu;
            std::vector<uint32_t> freeSlotIndices;
            std::vector<T> buffer;

            const uint32_t allocate(){
                uint32_t index;
                if(freeSlotIndices.size() > 0){
                    index = freeSlotIndices.back();
                    freeSlotIndices.pop_back();
                } else {
                    LU_ASSERT(sizeCpu < capacity, "SlotBufferCpu", "allocate", "Exceeded SlotBufferCpu capacity.")
                    index = sizeCpu++;
                }
                return index;
            }


        };
}
}