#include "Renderer.hpp"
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
              loadingScene(loadingBridge, loadingConfig) {
        }

        Renderer::~Renderer() {
            // run() may leave up to MAX_FRAMES_IN_FLIGHT submissions pending.
            LU_CHECK_VULKAN(vkDeviceWaitIdle(vkDevice), "Renderer::~Renderer", "vkDeviceWaitIdle")
            gameScene.flushAllDeletions();
            loadingScene.flushAllDeletions();
        }

        void Renderer::run(FramerateMonitor& framerateMonitor) {
            while (Core::isRunning.load(std::memory_order_relaxed)) {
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

                const ModeEnum mode = GetLoadingMode().load(std::memory_order_acquire);
                RenderScene& activeScene = (mode == ModeEnum::Loading) ? loadingScene : gameScene;

                activeScene.flushDeletions(frameIndex);
                activeScene.processEcsRequests(frameIndex);
                activeScene.recordFullFrame(frameIndex, command[frameIndex]);

                const VkResult presentResult = submit();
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
        }

        void Renderer::recreateSwapchain() {
            Core::recreateSwapchain();
            gameScene.onSwapchainRecreated();
            loadingScene.onSwapchainRecreated();
        }

        VkResult Renderer::submit() {
            const auto& cmd = command[frameIndex];
            cmd.submitGraphics(frameIndex);
            return cmd.presentGraphics();
        }

    } // namespace Core
} // namespace Lu
