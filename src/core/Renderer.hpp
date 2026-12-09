#pragma once

#include "Global.hpp"
#include "Command.hpp"
#include "RenderScene.hpp"
#include "RenderSceneConfig.hpp"
#include "WorldRenderBridge.hpp"
#include "FramerateMonitor.hpp"

namespace Lu {
    namespace Core {

        // Orchestrates swapchain/window presentation and owns two independent RenderScenes:
        //  - gameScene    (paired with gameBridge)
        //  - loadingScene (paired with loadingBridge)
        // All GPU mutations arrive exclusively via EcsRequest on each scene's WorldRenderBridge.
        class Renderer {
        public:
            Renderer(WorldRenderBridge& gameBridge,
                     WorldRenderBridge& loadingBridge,
                     const RenderSceneConfig& gameConfig = RenderSceneConfig::GameDefault(),
                     const RenderSceneConfig& loadingConfig = RenderSceneConfig::LoadingPreset());
            ~Renderer();

            Renderer(const Renderer&) = delete;
            Renderer& operator=(const Renderer&) = delete;

            void run(FramerateMonitor& framerateMonitor);

            RenderScene& getGameScene() { return gameScene; }
            RenderScene& getLoadingScene() { return loadingScene; }

        private:
            void recreateSwapchain();
            VkResult submit();

            uint32_t frameIndex{0};
            std::array<Command, MAX_FRAMES_IN_FLIGHT> command;
            Command backgroundUploadCommand;

            RenderScene gameScene;
            RenderScene loadingScene;
        };

    } // namespace Core
} // namespace Lu
