#pragma once

#include "Global.hpp"
#include "vma/vk_mem_alloc.h"

namespace Lu
{
    namespace Core
    {
        inline VmaAllocator vmaAllocator;

        struct VramStats {
            uint32_t allocationCount{0};
            uint64_t allocationBytes{0};
            uint32_t blockCount{0};
            uint64_t blockBytes{0};
        };

        inline VramStats getVramStats() {
            VramStats out{};
            if (!vmaAllocator) return out;
            VmaTotalStatistics stats{};
            vmaCalculateStatistics(vmaAllocator, &stats);
            out.allocationCount = stats.total.statistics.allocationCount;
            out.allocationBytes = stats.total.statistics.allocationBytes;
            out.blockCount      = stats.total.statistics.blockCount;
            out.blockBytes      = stats.total.statistics.blockBytes;
            return out;
        }

        void createAllocator();
        void destroyAllocator();
    }
}