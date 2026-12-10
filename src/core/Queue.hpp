#pragma once

#include "Global.hpp"

namespace Lu
{
    namespace Core
    {
        inline VkQueue vkQueue;
        inline std::mutex vkQueueMutex;

        void getQueue();
    }
}