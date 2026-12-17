#include "Queue.hpp"
#include "PhysicalDevice.hpp"
#include "Device.hpp"

namespace Lu
{
    namespace Core
    {
        void getQueue()
        {
            vkGetDeviceQueue
            (vkDevice,
            queueFamilyIndex,
            0,
            &vkQueue);

            if(hasDedicatedComputeQueue && computeQueueFamilyIndex != queueFamilyIndex)
            {
                vkGetDeviceQueue(vkDevice, computeQueueFamilyIndex, 0, &mlComputeQueue);
            }
            else
            {
                mlComputeQueue = vkQueue;
            }

            #ifdef LU_DEBUG
            LU_LOGI("Queue", "got", "")
            #endif
        }
    }
}