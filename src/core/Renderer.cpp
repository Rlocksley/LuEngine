#include "Renderer.hpp"
#include "LoadingProgress.hpp"
#include "Core.hpp"
#include "Constant.hpp"
#include "Swapchain.hpp"
#include "Exit.hpp"

namespace Lu {
    namespace Core {

        Renderer::Renderer(WorldRenderBridge& gameBridge,
                           WorldRenderBridge& loadingBridge,
                           const RenderSceneConfig& gameConfig,
                           const RenderSceneConfig& loadingConfig)
            : command{},
              backgroundUploadCommand{},
              gameScene(gameBridge, gameConfig),
              loadingScene(loadingBridge, loadingConfig),
              bgTargetScene(&loadingScene) {
        }

        Renderer::~Renderer() {
            // Ensure background worker is stopped if run() exited early.
            if (bgWorkerThread.joinable()) {
                {
                    std::lock_guard<std::mutex> lock(bgMutex);
                    bgStopRequested = true;
                }
                bgCv.notify_all();
                bgWorkerThread.join();
            }

            // run() may leave up to MAX_FRAMES_IN_FLIGHT submissions pending.
            LU_CHECK_VULKAN(vkDeviceWaitIdle(vkDevice), "Renderer::~Renderer", "vkDeviceWaitIdle")
            gameScene.flushAllDeletions();
            loadingScene.flushAllDeletions();
        }

        void Renderer::pauseBackgroundWorker() {
            std::unique_lock<std::mutex> lock(bgMutex);
            if (bgStopRequested || !bgWorkerThread.joinable()) return;
            bgPauseRequested = true;
            bgCv.notify_all();
            bgCv.wait(lock, [&]() { return bgPaused || bgStopRequested; });
        }

        void Renderer::resumeBackgroundWorker() {
            {
                std::lock_guard<std::mutex> lock(bgMutex);
                bgPauseRequested = false;
            }
            bgCv.notify_all();
        }

        void Renderer::backgroundWorkerLoop() {
            uint32_t bgFrameIndex = 0;
            while (true) {
                RenderScene* target = nullptr;
                {
                    std::unique_lock<std::mutex> lock(bgMutex);
                    if (bgStopRequested || !Core::isRunning.load(std::memory_order_relaxed)) {
                        bgPaused = true;
                        bgCv.notify_all();
                        break;
                    }
                    if (bgPauseRequested) {
                        bgPaused = true;
                        bgCv.notify_all();
                        bgCv.wait(lock, [&]() {
                            return !bgPauseRequested || bgStopRequested ||
                                !Core::isRunning.load(std::memory_order_relaxed);
                        });
                        bgPaused = false;
                        if (bgStopRequested || !Core::isRunning.load(std::memory_order_relaxed)) {
                            bgPaused = true;
                            bgCv.notify_all();
                            break;
                        }
                    }
                    target = bgTargetScene;
                }

                if (target && target->processEcsRequests(
                        bgFrameIndex, MAX_ECS_REQUESTS_PROCESSED_PER_FRAME, /*flushAllMultiMesh=*/true)) {
                    backgroundUploadCommand.waitForFence();
                    target->flushDeletions(bgFrameIndex);
                    target->recordUploadsOnly(bgFrameIndex, backgroundUploadCommand);
                    backgroundUploadCommand.submit();
                    backgroundUploadCommand.waitForFence();

                    const uint64_t barrier = target->takePendingBarrierToken();
                    if (barrier > 0) {
                        target->publishCompletedBarrier(barrier);
                        if (target == &gameScene) {
                            GetTransitionState().completedGameBarrierToken.store(barrier, std::memory_order_release);
                            GetLoadingProgress().setGameReady(true);
                        } else {
                            GetTransitionState().completedLoadingBarrierToken.store(barrier, std::memory_order_release);
                        }
                    }
                    bgFrameIndex = (bgFrameIndex + 1) % MAX_FRAMES_IN_FLIGHT;
                } else {
                    std::unique_lock<std::mutex> lock(bgMutex);
                    if (!bgPauseRequested && !bgStopRequested &&
                        Core::isRunning.load(std::memory_order_relaxed)) {
                        bgCv.wait_for(lock, std::chrono::milliseconds(1));
                    }
                }
            }
        }

        void Renderer::performModeHandoff(RenderMode newMode) {
            // 1. Pause Background Render Worker so it finishes any active upload fence and releases targetScene.
            pauseBackgroundWorker();

            // 2. Wait for all active in-flight GPU frames of the outgoing scene to finish.
            for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
                command[i].waitForFence();
            }

            RenderScene& outgoingScene = (currentActiveMode == RenderMode::Loading) ? loadingScene : gameScene;
            RenderScene& incomingScene = (newMode == RenderMode::Loading) ? loadingScene : gameScene;
            outgoingScene.flushAllDeletions();
            incomingScene.flushAllDeletions();

            // 3. Flush held keys/buttons on the outgoing world so no input gets stuck across transitions.
            outgoingScene.getBridge().inputChannel.pushResetAllEvent(glfwGetTime());

            // 4. Atomically swap active/background scene ownership.
            currentActiveMode = newMode;
            GetTransitionState().activeRenderMode.store(newMode, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(bgMutex);
                bgTargetScene = (newMode == RenderMode::Loading) ? &gameScene : &loadingScene;
            }

            // 5. Resume Background Render Worker on the newly inactive scene and wake Loading ECS if needed.
            resumeBackgroundWorker();
            GetTransitionState().notifyLoadingEcs();
        }

        void Renderer::run(FramerateMonitor& framerateMonitor) {
            currentActiveMode = GetRenderMode().load(std::memory_order_acquire);
            GetTransitionState().activeRenderMode.store(currentActiveMode, std::memory_order_release);
            bgStopRequested = false;
            bgPauseRequested = false;
            bgPaused = false;
            bgTargetScene = (currentActiveMode == RenderMode::Loading) ? &gameScene : &loadingScene;

            bgWorkerThread = std::thread([this]() { backgroundWorkerLoop(); });

            while (Core::isRunning.load(std::memory_order_relaxed)) {
                // Auto-switch back to Game once Game's LoadingBarrier finishes on the Background Worker
                // and any requested minimum loading display time has elapsed.
                auto& ts = GetTransitionState();
                if (currentActiveMode == RenderMode::Loading && ts.autoSwitchToGame.load(std::memory_order_acquire)) {
                    const uint64_t targetToken = ts.pendingGameBarrierToken.load(std::memory_order_acquire);
                    if (targetToken > 0 &&
                        ts.completedGameBarrierToken.load(std::memory_order_acquire) >= targetToken) {
                        const int64_t minTimeNs = ts.minSwitchTimeNs.load(std::memory_order_acquire);
                        const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
                        if (minTimeNs == 0 || nowNs >= minTimeNs) {
                            ts.pendingGameBarrierToken.store(0, std::memory_order_release);
                            ts.minSwitchTimeNs.store(0, std::memory_order_release);
                            GetRenderMode().store(RenderMode::Game, std::memory_order_release);
                        }
                    }
                }

                // Frame-boundary mode handoff if requestedMode changed.
                const RenderMode requestedMode = GetRenderMode().load(std::memory_order_acquire);
                if (requestedMode != currentActiveMode) {
                    performModeHandoff(requestedMode);
                }

                // Reuse the command buffer and frame-indexed resources only
                // after this frame slot's previous submission has completed.
                command[frameIndex].waitForFence();

                const VkResult acquireResult = Core::getSwapchainImageIndex(frameIndex);
                if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
                    recreateSwapchain();
                    if (!Core::updateCore()) break;
                    continue;
                }

                // Poll OS/GLFW input right after VSync/acquire so input isn't aged by a full frame wait.
                if (!Core::updateCore()) {
                    break;
                }

                RenderScene& activeScene = (currentActiveMode == RenderMode::Loading) ? loadingScene : gameScene;
                activeScene.flushDeletions(frameIndex);
                activeScene.processEcsRequests(frameIndex);
                activeScene.recordFullFrame(frameIndex, command[frameIndex]);

                const VkResult presentResult = submit();

                // Publish any LoadingBarrier reached on the active scene too.
                if (const uint64_t barrier = activeScene.takePendingBarrierToken(); barrier > 0) {
                    activeScene.publishCompletedBarrier(barrier);
                    if (&activeScene == &gameScene) {
                        ts.completedGameBarrierToken.store(barrier, std::memory_order_release);
                    } else {
                        ts.completedLoadingBarrierToken.store(barrier, std::memory_order_release);
                    }
                }

                framerateMonitor.recordRendererFrameAndPrint();
                frameIndex = (frameIndex + 1) % MAX_FRAMES_IN_FLIGHT;

                if (acquireResult == VK_SUBOPTIMAL_KHR || presentResult == VK_SUBOPTIMAL_KHR ||
                    presentResult == VK_ERROR_OUT_OF_DATE_KHR) {
                    recreateSwapchain();
                }
            }

            if (Core::isRunning.load(std::memory_order_relaxed)) {
                Core::isRunning.store(false, std::memory_order_relaxed);
            }

            // Stop and join the Background Render Worker before returning.
            {
                std::lock_guard<std::mutex> lock(bgMutex);
                bgStopRequested = true;
            }
            bgCv.notify_all();
            if (bgWorkerThread.joinable()) {
                bgWorkerThread.join();
            }

            // Wake Loading ECS thread so it can exit cleanly.
            GetTransitionState().notifyLoadingEcs();
        }

        void Renderer::recreateSwapchain() {
            pauseBackgroundWorker();
            Core::recreateSwapchain();
            gameScene.onSwapchainRecreated();
            loadingScene.onSwapchainRecreated();
            resumeBackgroundWorker();
        }

        VkResult Renderer::submit() {
            const auto& cmd = command[frameIndex];
            cmd.submitGraphics(frameIndex);
            return cmd.presentGraphics();
        }

    } // namespace Core
} // namespace Lu
