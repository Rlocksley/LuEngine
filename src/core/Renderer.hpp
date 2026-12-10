#pragma once

#include "Global.hpp"
#include "Command.hpp"
#include "RenderScene.hpp"
#include "RenderSceneConfig.hpp"
#include "WorldRenderBridge.hpp"
#include "TransitionState.hpp"
#include "FramerateMonitor.hpp"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace Lu {
    namespace Core {

        // Orchestrates swapchain/window presentation and owns two independent RenderScenes:
        //  - gameScene    (paired with gameBridge)
        //  - loadingScene (paired with loadingBridge)
        //
        // Runs two render threads inside run():
        //  1. Active Render Thread (caller / Main GLFW thread): renders the active RenderScene to swapchain.
        //  2. Background Render Worker Thread: drains EcsRequests and submits upload-only GPU transfers
        //     for the inactive RenderScene so assets are resident on GPU before switching modes.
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

            void backgroundWorkerLoop();
            void pauseBackgroundWorker();
            void resumeBackgroundWorker();
            void performModeHandoff(RenderMode newMode);

            uint32_t frameIndex{0};
            std::array<Command, MAX_FRAMES_IN_FLIGHT> command;
            Command backgroundUploadCommand;

            RenderScene gameScene;
            RenderScene loadingScene;

            // Active/Background scene ownership handoff state
            RenderMode currentActiveMode{RenderMode::Game};
            std::mutex bgMutex;
            std::condition_variable bgCv;
            bool bgPauseRequested{false};
            bool bgPaused{false};
            bool bgStopRequested{false};
            RenderScene* bgTargetScene{nullptr};
            std::thread bgWorkerThread;
        };

    } // namespace Core
} // namespace Lu
