#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Image.hpp"

namespace Lu
{
    namespace Core
    {
        // Depth prepass targets that are sampled by the tile light culling compute shader.
        //
        // One image per frame in flight: the prepass of frame N+1 never writes an image that
        // the light culling of frame N might still be reading. The only thing that orders the
        // reuse of a slot is the fence wait of that frame slot (Command::waitForFence), so no
        // cross-frame image barrier is needed.
        struct DepthMaps
        {
            std::array<Image, MAX_FRAMES_IN_FLIGHT> images;

            // Same views as images[i].vkImageView; kept in an array so that a DescriptorSet
            // can reference them per frame (see DescriptorSet::addSampledImagePerFrame).
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> views{};
        };

        inline DepthMaps depthMaps;

        void createDepthMaps();
        void destroyDepthMaps();
    }
}
