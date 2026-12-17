#pragma once

#include "Global.hpp"

namespace Lu
{
    namespace Core
    {
        inline VkQueue vkQueue;
        inline std::mutex vkQueueMutex;
        inline VkQueue mlComputeQueue{VK_NULL_HANDLE};
        inline std::mutex mlComputeQueueMutex;

        void getQueue();
    }
}