#include "DepthMaps.hpp"
#include "PhysicalDevice.hpp"
#include "Swapchain.hpp"

namespace Lu
{
    namespace Core
    {
        void createDepthMaps()
        {
            for(uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
            {
                depthMaps.images[i] =
                Image
                (vkExtent2D.width, vkExtent2D.height,
                depthVkFormat,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_SAMPLE_COUNT_1_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT);

                depthMaps.views[i] = depthMaps.images[i].vkImageView;
            }

            #ifdef LU_DEBUG
            LU_LOGI("DepthMaps", "created", "")
            #endif
        }

        void destroyDepthMaps()
        {
            for(uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
            {
                depthMaps.images[i].destroy();
                depthMaps.views[i] = VK_NULL_HANDLE;
            }
        }
    }
}
