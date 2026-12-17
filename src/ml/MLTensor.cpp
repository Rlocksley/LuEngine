#include "MLTensor.hpp"

#include <sstream>

namespace Lu::ML {

    // =========================================================================
    // TensorShape
    // =========================================================================

    TensorShape TensorShape::contiguous(std::initializer_list<uint32_t> dimList) {
        std::vector<uint32_t> vec(dimList);
        return contiguous(vec);
    }

    TensorShape TensorShape::contiguous(const std::vector<uint32_t>& dimVec) {
        LU_ASSERT(dimVec.size() <= kMaxRank, "TensorShape", "contiguous", "Rank exceeds kMaxRank (8).");
        TensorShape s{};
        s.rank = static_cast<uint32_t>(dimVec.size());
        for (uint32_t i = 0; i < s.rank; ++i) {
            LU_ASSERT(dimVec[i] > 0, "TensorShape", "contiguous", "All tensor dimensions must be > 0.");
            s.dims[i] = dimVec[i];
        }
        uint64_t stride = 1;
        for (uint32_t i = s.rank; i > 0; --i) {
            s.strides[i - 1] = stride;
            stride *= s.dims[i - 1];
        }
        return s;
    }

    uint64_t TensorShape::elementCount() const noexcept {
        if (rank == 0) return 0;
        uint64_t total = 1;
        for (uint32_t i = 0; i < rank; ++i) {
            total *= dims[i];
        }
        return total;
    }

    bool TensorShape::isContiguous() const noexcept {
        uint64_t expected = 1;
        for (uint32_t i = rank; i > 0; --i) {
            if (dims[i - 1] > 1 && strides[i - 1] != expected) {
                return false;
            }
            expected *= dims[i - 1];
        }
        return true;
    }

    bool TensorShape::operator==(const TensorShape& other) const noexcept {
        if (rank != other.rank) return false;
        for (uint32_t i = 0; i < rank; ++i) {
            if (dims[i] != other.dims[i] || strides[i] != other.strides[i]) {
                return false;
            }
        }
        return true;
    }

    std::string TensorShape::toString() const {
        std::ostringstream os;
        os << "[";
        for (uint32_t i = 0; i < rank; ++i) {
            if (i > 0) os << ", ";
            os << dims[i];
        }
        os << "]";
        return os.str();
    }

    // =========================================================================
    // BufferTensor
    // =========================================================================

    BufferTensor::BufferTensor(const TensorShape& shape, DType dtype, VkBufferUsageFlags extraUsage)
        : shape_(shape), dtype_(dtype), byteSize_(shape.byteSize(dtype)) {
        LU_ASSERT(byteSize_ > 0, "BufferTensor", "BufferTensor", "BufferTensor byteSize must be > 0.");

        const VkBufferUsageFlags usage =
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT |
            extraUsage;

        VkBufferCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        createInfo.size = byteSize_;
        createInfo.usage = usage;
        createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        LU_CHECK_VULKAN(
            vmaCreateBuffer(Core::vmaAllocator, &createInfo, &allocInfo,
                            &vkBuffer_, &vmaAllocation_, nullptr),
            "BufferTensor", "vmaCreateBuffer");

        VkBufferDeviceAddressInfo addrInfo{};
        addrInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        addrInfo.buffer = vkBuffer_;
        deviceAddress_ = vkGetBufferDeviceAddress(Core::vkDevice, &addrInfo);
        LU_ASSERT(deviceAddress_ != 0, "BufferTensor", "BufferTensor", "Failed to query VkDeviceAddress.");
    }

    BufferTensor::~BufferTensor() {
        destroy();
    }

    BufferTensor::BufferTensor(BufferTensor&& other) noexcept
        : shape_(other.shape_)
        , dtype_(other.dtype_)
        , vkBuffer_(other.vkBuffer_)
        , vmaAllocation_(other.vmaAllocation_)
        , deviceAddress_(other.deviceAddress_)
        , byteSize_(other.byteSize_) {
        other.vkBuffer_ = VK_NULL_HANDLE;
        other.vmaAllocation_ = nullptr;
        other.deviceAddress_ = 0;
        other.byteSize_ = 0;
    }

    BufferTensor& BufferTensor::operator=(BufferTensor&& other) noexcept {
        if (this != &other) {
            destroy();
            shape_ = other.shape_;
            dtype_ = other.dtype_;
            vkBuffer_ = other.vkBuffer_;
            vmaAllocation_ = other.vmaAllocation_;
            deviceAddress_ = other.deviceAddress_;
            byteSize_ = other.byteSize_;
            other.vkBuffer_ = VK_NULL_HANDLE;
            other.vmaAllocation_ = nullptr;
            other.deviceAddress_ = 0;
            other.byteSize_ = 0;
        }
        return *this;
    }

    void BufferTensor::destroy() {
        if (vkBuffer_ != VK_NULL_HANDLE && vmaAllocation_ != nullptr) {
            vmaDestroyBuffer(Core::vmaAllocator, vkBuffer_, vmaAllocation_);
            vkBuffer_ = VK_NULL_HANDLE;
            vmaAllocation_ = nullptr;
            deviceAddress_ = 0;
            byteSize_ = 0;
        }
    }

    TensorView BufferTensor::view() const noexcept {
        TensorView v{};
        v.storageKind = TensorStorageKind::BufferND;
        v.dtype = dtype_;
        v.shape = shape_;
        v.vkBuffer = vkBuffer_;
        v.deviceAddress = deviceAddress_;
        v.byteOffset = 0;
        v.byteSize = byteSize_;
        return v;
    }

    TensorView BufferTensor::slice(VkDeviceSize byteOffset, const TensorShape& subShape) const {
        const VkDeviceSize subBytes = subShape.byteSize(dtype_);
        LU_ASSERT(byteOffset + subBytes <= byteSize_,
            "BufferTensor", "slice", "Sub-tensor slice exceeds BufferTensor bounds.");
        TensorView v{};
        v.storageKind = TensorStorageKind::BufferND;
        v.dtype = dtype_;
        v.shape = subShape;
        v.vkBuffer = vkBuffer_;
        v.deviceAddress = deviceAddress_ + byteOffset;
        v.byteOffset = byteOffset;
        v.byteSize = subBytes;
        return v;
    }

    // =========================================================================
    // ImageTensor
    // =========================================================================

    ImageTensor ImageTensor::create1D(uint32_t width, VkFormat format, DType dtype) {
        return ImageTensor(
            TensorStorageKind::Image1D,
            TensorShape::contiguous({width}),
            dtype, format, VkExtent3D{width, 1, 1}, 1);
    }

    ImageTensor ImageTensor::create2D(uint32_t width, uint32_t height, VkFormat format, DType dtype) {
        return ImageTensor(
            TensorStorageKind::Image2D,
            TensorShape::contiguous({height, width}),
            dtype, format, VkExtent3D{width, height, 1}, 1);
    }

    ImageTensor ImageTensor::create3D(uint32_t width, uint32_t height, uint32_t depth, VkFormat format, DType dtype) {
        return ImageTensor(
            TensorStorageKind::Image3D,
            TensorShape::contiguous({depth, height, width}),
            dtype, format, VkExtent3D{width, height, depth}, 1);
    }

    ImageTensor ImageTensor::create2DArray(uint32_t width, uint32_t height, uint32_t layers, VkFormat format, DType dtype) {
        LU_ASSERT(layers > 0, "ImageTensor", "create2DArray", "arrayLayers must be > 0.");
        return ImageTensor(
            TensorStorageKind::Image2DArray,
            TensorShape::contiguous({layers, height, width}),
            dtype, format, VkExtent3D{width, height, 1}, layers);
    }

    ImageTensor::ImageTensor(TensorStorageKind kind, const TensorShape& shape, DType dtype,
                             VkFormat format, VkExtent3D extent, uint32_t arrayLayers)
        : storageKind_(kind)
        , shape_(shape)
        , dtype_(dtype)
        , vkFormat_(format)
        , extent_(extent)
        , arrayLayers_(arrayLayers) {
        VkImageType imageType = VK_IMAGE_TYPE_2D;
        VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;
        switch (kind) {
            case TensorStorageKind::Image1D:
                imageType = VK_IMAGE_TYPE_1D;
                viewType = VK_IMAGE_VIEW_TYPE_1D;
                break;
            case TensorStorageKind::Image2D:
                imageType = VK_IMAGE_TYPE_2D;
                viewType = VK_IMAGE_VIEW_TYPE_2D;
                break;
            case TensorStorageKind::Image3D:
                imageType = VK_IMAGE_TYPE_3D;
                viewType = VK_IMAGE_VIEW_TYPE_3D;
                break;
            case TensorStorageKind::Image2DArray:
                imageType = VK_IMAGE_TYPE_2D;
                viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
                break;
            default:
                LU_ASSERT(false, "ImageTensor", "ImageTensor", "Invalid TensorStorageKind for ImageTensor.");
        }

        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = imageType;
        imageInfo.extent = extent_;
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = arrayLayers_;
        imageInfo.format = vkFormat_;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        imageInfo.usage =
            VK_IMAGE_USAGE_STORAGE_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        LU_CHECK_VULKAN(
            vmaCreateImage(Core::vmaAllocator, &imageInfo, &allocInfo,
                           &vkImage_, &vmaAllocation_, nullptr),
            "ImageTensor", "vmaCreateImage");

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = vkImage_;
        viewInfo.viewType = viewType;
        viewInfo.format = vkFormat_;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = arrayLayers_;

        LU_CHECK_VULKAN(
            vkCreateImageView(Core::vkDevice, &viewInfo, nullptr, &vkImageView_),
            "ImageTensor", "vkCreateImageView");
    }

    ImageTensor::~ImageTensor() {
        destroy();
    }

    ImageTensor::ImageTensor(ImageTensor&& other) noexcept
        : storageKind_(other.storageKind_)
        , shape_(other.shape_)
        , dtype_(other.dtype_)
        , vkFormat_(other.vkFormat_)
        , extent_(other.extent_)
        , arrayLayers_(other.arrayLayers_)
        , vkImage_(other.vkImage_)
        , vkImageView_(other.vkImageView_)
        , vmaAllocation_(other.vmaAllocation_)
        , currentLayout_(other.currentLayout_) {
        other.vkImage_ = VK_NULL_HANDLE;
        other.vkImageView_ = VK_NULL_HANDLE;
        other.vmaAllocation_ = nullptr;
        other.currentLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    ImageTensor& ImageTensor::operator=(ImageTensor&& other) noexcept {
        if (this != &other) {
            destroy();
            storageKind_ = other.storageKind_;
            shape_ = other.shape_;
            dtype_ = other.dtype_;
            vkFormat_ = other.vkFormat_;
            extent_ = other.extent_;
            arrayLayers_ = other.arrayLayers_;
            vkImage_ = other.vkImage_;
            vkImageView_ = other.vkImageView_;
            vmaAllocation_ = other.vmaAllocation_;
            currentLayout_ = other.currentLayout_;
            other.vkImage_ = VK_NULL_HANDLE;
            other.vkImageView_ = VK_NULL_HANDLE;
            other.vmaAllocation_ = nullptr;
            other.currentLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
        }
        return *this;
    }

    void ImageTensor::destroy() {
        if (vkImageView_ != VK_NULL_HANDLE) {
            vkDestroyImageView(Core::vkDevice, vkImageView_, nullptr);
            vkImageView_ = VK_NULL_HANDLE;
        }
        if (vkImage_ != VK_NULL_HANDLE && vmaAllocation_ != nullptr) {
            vmaDestroyImage(Core::vmaAllocator, vkImage_, vmaAllocation_);
            vkImage_ = VK_NULL_HANDLE;
            vmaAllocation_ = nullptr;
        }
        currentLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    void ImageTensor::recordLayoutTransition(
        VkCommandBuffer cmd,
        VkImageLayout newLayout,
        VkPipelineStageFlags2 srcStage,
        VkAccessFlags2 srcAccess,
        VkPipelineStageFlags2 dstStage,
        VkAccessFlags2 dstAccess) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = srcStage;
        barrier.srcAccessMask = srcAccess;
        barrier.dstStageMask = dstStage;
        barrier.dstAccessMask = dstAccess;
        barrier.oldLayout = currentLayout_;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = vkImage_;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, arrayLayers_};

        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);

        currentLayout_ = newLayout;
    }

    TensorView ImageTensor::view() const noexcept {
        TensorView v{};
        v.storageKind = storageKind_;
        v.dtype = dtype_;
        v.shape = shape_;
        v.vkImage = vkImage_;
        v.vkImageView = vkImageView_;
        v.vkFormat = vkFormat_;
        v.extent = extent_;
        v.arrayLayers = arrayLayers_;
        v.currentLayout = currentLayout_;
        return v;
    }

} // namespace Lu::ML
