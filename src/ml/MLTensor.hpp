#pragma once

#include "Global.hpp"
#include "Allocator.hpp"
#include "Device.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace Lu::ML {

    enum class DType : uint8_t {
        FP32 = 0,
        FP16 = 1,
        U32  = 2,
        I32  = 3,
        U8Norm = 4
    };

    constexpr uint32_t dtypeByteSize(DType dtype) noexcept {
        switch (dtype) {
            case DType::FP32:   return 4u;
            case DType::FP16:   return 2u;
            case DType::U32:    return 4u;
            case DType::I32:    return 4u;
            case DType::U8Norm: return 1u;
        }
        return 4u;
    }

    inline const char* dtypeName(DType dtype) noexcept {
        switch (dtype) {
            case DType::FP32:   return "FP32";
            case DType::FP16:   return "FP16";
            case DType::U32:    return "U32";
            case DType::I32:    return "I32";
            case DType::U8Norm: return "U8Norm";
        }
        return "Unknown";
    }

    constexpr VkFormat dtypeDefaultVkFormat(DType dtype, uint32_t channels = 1) noexcept {
        switch (dtype) {
            case DType::FP32:
                return (channels == 4) ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R32_SFLOAT;
            case DType::FP16:
                return (channels == 4) ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R16_SFLOAT;
            case DType::U8Norm:
                return (channels == 4) ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM;
            case DType::U32:
                return (channels == 4) ? VK_FORMAT_R32G32B32A32_UINT : VK_FORMAT_R32_UINT;
            case DType::I32:
                return (channels == 4) ? VK_FORMAT_R32G32B32A32_SINT : VK_FORMAT_R32_SINT;
        }
        return VK_FORMAT_R32_SFLOAT;
    }

    enum class TensorStorageKind : uint8_t {
        BufferND     = 0,
        Image1D      = 1,
        Image2D      = 2,
        Image3D      = 3,
        Image2DArray = 4
    };

    inline const char* storageKindName(TensorStorageKind kind) noexcept {
        switch (kind) {
            case TensorStorageKind::BufferND:     return "BufferND";
            case TensorStorageKind::Image1D:      return "Image1D";
            case TensorStorageKind::Image2D:      return "Image2D";
            case TensorStorageKind::Image3D:      return "Image3D";
            case TensorStorageKind::Image2DArray: return "Image2DArray";
        }
        return "Unknown";
    }

    struct TensorShape {
        static constexpr uint32_t kMaxRank = 8;

        std::array<uint32_t, kMaxRank> dims{};
        std::array<uint64_t, kMaxRank> strides{}; // in elements
        uint32_t rank{0};

        TensorShape() = default;

        static TensorShape contiguous(std::initializer_list<uint32_t> dimList);
        static TensorShape contiguous(const std::vector<uint32_t>& dimVec);

        uint64_t elementCount() const noexcept;
        uint64_t byteSize(DType dtype) const noexcept { return elementCount() * dtypeByteSize(dtype); }
        bool isContiguous() const noexcept;
        bool operator==(const TensorShape& other) const noexcept;
        bool operator!=(const TensorShape& other) const noexcept { return !(*this == other); }
        std::string toString() const;
    };

    // Non-owning view over either a BufferTensor or an ImageTensor.
    struct TensorView {
        TensorStorageKind storageKind{TensorStorageKind::BufferND};
        DType dtype{DType::FP32};
        TensorShape shape{};

        // BufferND fields
        VkBuffer vkBuffer{VK_NULL_HANDLE};
        VkDeviceAddress deviceAddress{0};
        VkDeviceSize byteOffset{0};
        VkDeviceSize byteSize{0};

        // Image fields
        VkImage vkImage{VK_NULL_HANDLE};
        VkImageView vkImageView{VK_NULL_HANDLE};
        VkFormat vkFormat{VK_FORMAT_UNDEFINED};
        VkExtent3D extent{0, 0, 0};
        uint32_t arrayLayers{1};
        VkImageLayout currentLayout{VK_IMAGE_LAYOUT_UNDEFINED};

        bool isBuffer() const noexcept { return storageKind == TensorStorageKind::BufferND; }
        bool isImage() const noexcept { return storageKind != TensorStorageKind::BufferND; }
        bool valid() const noexcept {
            return isBuffer() ? (vkBuffer != VK_NULL_HANDLE && deviceAddress != 0)
                              : (vkImage != VK_NULL_HANDLE && vkImageView != VK_NULL_HANDLE);
        }
    };

    // Device-local n-D VkBuffer tensor with 64-bit VkDeviceAddress (BDA).
    class BufferTensor {
    public:
        BufferTensor() = default;
        BufferTensor(const TensorShape& shape, DType dtype,
                     VkBufferUsageFlags extraUsage = 0);
        ~BufferTensor();

        BufferTensor(const BufferTensor&) = delete;
        BufferTensor& operator=(const BufferTensor&) = delete;

        BufferTensor(BufferTensor&& other) noexcept;
        BufferTensor& operator=(BufferTensor&& other) noexcept;

        void destroy();

        TensorView view() const noexcept;
        TensorView slice(VkDeviceSize byteOffset, const TensorShape& subShape) const;

        const TensorShape& shape() const noexcept { return shape_; }
        DType dtype() const noexcept { return dtype_; }
        VkBuffer vkBuffer() const noexcept { return vkBuffer_; }
        VkDeviceAddress deviceAddress() const noexcept { return deviceAddress_; }
        VkDeviceSize byteSize() const noexcept { return byteSize_; }
        bool valid() const noexcept { return vkBuffer_ != VK_NULL_HANDLE; }

    private:
        TensorShape shape_{};
        DType dtype_{DType::FP32};
        VkBuffer vkBuffer_{VK_NULL_HANDLE};
        VmaAllocation vmaAllocation_{nullptr};
        VkDeviceAddress deviceAddress_{0};
        VkDeviceSize byteSize_{0};
    };

    // Device-local VkImage tensor supporting 1D, 2D, 3D, and 2DArray (4D batched/channel) views.
    class ImageTensor {
    public:
        ImageTensor() = default;

        static ImageTensor create1D(uint32_t width, VkFormat format, DType dtype = DType::FP32);
        static ImageTensor create2D(uint32_t width, uint32_t height, VkFormat format, DType dtype = DType::FP32);
        static ImageTensor create3D(uint32_t width, uint32_t height, uint32_t depth, VkFormat format, DType dtype = DType::FP32);
        static ImageTensor create2DArray(uint32_t width, uint32_t height, uint32_t layers, VkFormat format, DType dtype = DType::FP32);

        ~ImageTensor();

        ImageTensor(const ImageTensor&) = delete;
        ImageTensor& operator=(const ImageTensor&) = delete;

        ImageTensor(ImageTensor&& other) noexcept;
        ImageTensor& operator=(ImageTensor&& other) noexcept;

        void destroy();

        // Records a Vulkan 1.3 vkCmdPipelineBarrier2 image layout transition and updates currentLayout_.
        void recordLayoutTransition(
            VkCommandBuffer cmd,
            VkImageLayout newLayout,
            VkPipelineStageFlags2 srcStage,
            VkAccessFlags2 srcAccess,
            VkPipelineStageFlags2 dstStage,
            VkAccessFlags2 dstAccess);

        TensorView view() const noexcept;

        TensorStorageKind storageKind() const noexcept { return storageKind_; }
        const TensorShape& shape() const noexcept { return shape_; }
        DType dtype() const noexcept { return dtype_; }
        VkImage vkImage() const noexcept { return vkImage_; }
        VkImageView vkImageView() const noexcept { return vkImageView_; }
        VkFormat vkFormat() const noexcept { return vkFormat_; }
        VkExtent3D extent() const noexcept { return extent_; }
        uint32_t arrayLayers() const noexcept { return arrayLayers_; }
        VkImageLayout currentLayout() const noexcept { return currentLayout_; }
        void setTrackedLayout(VkImageLayout layout) noexcept { currentLayout_ = layout; }
        bool valid() const noexcept { return vkImage_ != VK_NULL_HANDLE && vkImageView_ != VK_NULL_HANDLE; }

    private:
        ImageTensor(TensorStorageKind kind, const TensorShape& shape, DType dtype,
                    VkFormat format, VkExtent3D extent, uint32_t arrayLayers);

        TensorStorageKind storageKind_{TensorStorageKind::Image2D};
        TensorShape shape_{};
        DType dtype_{DType::FP32};
        VkFormat vkFormat_{VK_FORMAT_UNDEFINED};
        VkExtent3D extent_{0, 0, 0};
        uint32_t arrayLayers_{1};
        VkImage vkImage_{VK_NULL_HANDLE};
        VkImageView vkImageView_{VK_NULL_HANDLE};
        VmaAllocation vmaAllocation_{nullptr};
        VkImageLayout currentLayout_{VK_IMAGE_LAYOUT_UNDEFINED};
    };

} // namespace Lu::ML
