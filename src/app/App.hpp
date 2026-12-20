#pragma once

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "Global.hpp"
#include "Constant.hpp"
#include "Core.hpp"
#include "flecs.h"
#include "Vertex.hpp"
#include "Renderer.hpp"
#include "ResourceHelpers.hpp"
#include "ModelLoader.hpp"
#include "modul/TransformGpuModule.hpp"
#include "modul/MultiMeshGpuModule.hpp"
#include "modul/LightModule.hpp"
#include "modul/Transform2DGpuModule.hpp"
#include "modul/Clip2DModule.hpp"
#include "modul/Camera2DModule.hpp"
#include "modul/Text2DModule.hpp"
#include "modul/Mesh2DModule.hpp"
#include "modul/WorldUIModule.hpp"
#include "modul/EcsRequestPhaseModule.hpp"
#include "modul/TransformModule.hpp"
#include "modul/Transform2DModule.hpp"
#include "ClickBox2DModule.hpp"
#include "UIModule.hpp"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "AIModule.hpp"
#include "MLPackage.hpp"
#include "MLModule.hpp"
#include "component/Mesh.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "component/Skeleton.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "PipelineConfig.hpp"
#include "Exit.hpp"
#include "WorldRenderBridge.hpp"
#include "TransitionState.hpp"
#include "LevelTransition.hpp"
#include "LevelScope.hpp"
#include "LoadingProgress.hpp"

namespace Lu{

    enum class ModulImportType{
        enabled,
        disabled,
    };

    struct CpuTexture {
        std::string name{};
        uint32_t width{0};
        uint32_t height{0};
        std::shared_ptr<uint8_t[]> pixels{nullptr};
        VkFormat vkFormat{VK_FORMAT_R8G8B8A8_SRGB};

        CpuTexture() = default;
        CpuTexture(const std::string& name, uint32_t width, uint32_t height, std::shared_ptr<uint8_t[]> pixels, VkFormat format = VK_FORMAT_R8G8B8A8_SRGB)
            : name(name), width(width), height(height), pixels(std::move(pixels)), vkFormat(format) {}
        CpuTexture(uint32_t width, uint32_t height, std::shared_ptr<uint8_t[]> pixels, VkFormat format = VK_FORMAT_R8G8B8A8_SRGB)
            : width(width), height(height), pixels(std::move(pixels)), vkFormat(format) {}
    };

    class App{
        std::unique_ptr<Core::WorldRenderBridge> gameBridge;
        std::unique_ptr<Core::WorldRenderBridge> loadingBridge;
        Core::RenderSceneConfig gameSceneConfig_;
        Core::RenderSceneConfig loadingSceneConfig_;
        Core::Renderer* renderer{nullptr};
        flecs::world* world;
        flecs::world* loadingWorld;

        std::vector<std::function<void(flecs::world&)>> moduleFuncs;
        std::vector<std::function<void(flecs::world&)>> loadingModuleFuncs;
        Core::RenderScene::PreEcsRequestsHook gamePreEcsRequestsHook_{};
        Core::RenderScene::PreRenderComputeHook gamePreRenderComputeHook_{};
        std::function<void()> gamePreRenderShutdownHook_{};
        std::shared_ptr<ML::MLBridge> mlBridge_{};
        std::shared_ptr<ML::MLPackage> mlPackage_{};

        static void importSharedRenderModules(flecs::world& targetWorld) {
            targetWorld.import<Module::EcsRequestPhases>();
            targetWorld.import<Module::Transform>();
            targetWorld.import<Module::TransformGpu>();
            targetWorld.import<Module::Mesh>();
            targetWorld.import<Module::Skeleton>();
            targetWorld.import<Module::AnimationStateMachine>();
            targetWorld.import<Module::MultiMeshGpu>();
            targetWorld.import<Module::Material>();
            targetWorld.import<Module::Light>();
            targetWorld.import<Module::InputState>();
            targetWorld.import<Module::Transform2D>();
            targetWorld.import<Module::Transform2DGpu>();
            targetWorld.import<Module::Clip2D>();
            targetWorld.import<Module::Camera2D>();
            targetWorld.import<Module::Text2D>();
            targetWorld.import<Module::Mesh2D>();
            targetWorld.import<Module::WorldUI>();
            targetWorld.import<Module::ClickBox2D>();
            targetWorld.import<Module::UIModule>();
        }

    public:
        App(const std::string& windowTitle, 
            bool fullscreen = false,
            const uint32_t windowWidth = 1000, const uint32_t windowHeight = 700,
            const VkSampleCountFlagBits vkSampleCountFlagBits = VK_SAMPLE_COUNT_1_BIT,
            const Core::RenderSceneConfig& gameSceneConfig = Core::RenderSceneConfig::GameDefault(),
            const Core::RenderSceneConfig& loadingSceneConfig = Core::RenderSceneConfig::LoadingPreset()
        ) {
            Core::windowTitle = windowTitle;
            Core::windowWidth = windowWidth;
            Core::windowHeight = windowHeight;
            Core::fullscreen = fullscreen;
            Core::vkSampleCountFlagBits = vkSampleCountFlagBits; 
            Core::createCore();

            gameBridge = std::make_unique<Core::WorldRenderBridge>(Core::WorldRole::Game);
            loadingBridge = std::make_unique<Core::WorldRenderBridge>(Core::WorldRole::Loading);
            Core::SetInputRoutingBridges(gameBridge.get(), loadingBridge.get());

            gameSceneConfig_ = gameSceneConfig;
            loadingSceneConfig_ = loadingSceneConfig;

            world = new flecs::world();
            loadingWorld = new flecs::world();
            Core::AttachWorldBridge(*world, *gameBridge);
            Core::AttachWorldBridge(*loadingWorld, *loadingBridge);
        }

        App& setGameSceneConfig(const Core::RenderSceneConfig& config) {
            gameSceneConfig_ = config;
            return *this;
        }

        App& setGamePreRenderComputeHook(Core::RenderScene::PreRenderComputeHook hook,
                                         std::function<void()> shutdownHook = {}) {
            gamePreRenderComputeHook_ = std::move(hook);
            gamePreRenderShutdownHook_ = std::move(shutdownHook);
            return *this;
        }

        // Enables the Lu::ML SubEngine for this App: wires MLPackage into RenderScene::recordFullFrame
        // and attaches a persistent MLBridge singleton to the Game ECS world (surviving LevelTransitions).
        App& enableML(VkDeviceSize stagingBytesPerFrame = 8ull * 1024ull * 1024ull,
                      VkDeviceSize readbackBytesPerFrame = 4ull * 1024ull * 1024ull) {
            if (!mlBridge_) {
                mlBridge_ = std::make_shared<ML::MLBridge>();
                mlPackage_ = std::make_shared<ML::MLPackage>(mlBridge_, stagingBytesPerFrame, readbackBytesPerFrame);
                auto pkg = mlPackage_;
                gamePreEcsRequestsHook_ = [pkg](Core::TexturePackage& textures, bool& markDescriptorsDirty) {
                    pkg->processBridgeCommands(textures, markDescriptorsDirty);
                };
                setGamePreRenderComputeHook(
                    [pkg](uint32_t frameIndex, const Core::Command& cmd,
                          Core::TexturePackage& textures, bool& markDescriptorsDirty) {
                        pkg->recordInlineFrame(frameIndex, cmd, textures, markDescriptorsDirty);
                    },
                    [pkg]() {
                        pkg->shutdown();
                    });
            }
            return *this;
        }

        App& setLoadingSceneConfig(const Core::RenderSceneConfig& config) {
            loadingSceneConfig_ = config;
            return *this;
        }

        ~App(){
            delete loadingWorld;
            delete world;
            delete renderer;
            Core::SetInputRoutingBridges(nullptr, nullptr);
            loadingBridge.reset();
            gameBridge.reset();
            Core::destroyCore();
        }

        App& registerMeshPipe(const GraphicsPipelineConfig& config){
            Assets::registerMeshPipe(*world, config);
            return *this;
        }

        App& registerTransparentMeshPipe(const TransparentGraphicsPipelineConfig& config){
            Assets::registerTransparentMeshPipe(*world, config);
            return *this;
        }

        App& registerFontPipe(const TransparentGraphics2DPipelineConfig& config){
            Assets::registerFontPipe(*world, config);
            return *this;
        }

        App& registerFont(const FontConfig& config){
            Assets::registerFont(*world, config);
            return *this;
        }

        App& registerFont(const std::string& name, const std::string& filePath,
            const uint32_t pixelSize = 48, const bool sdf = true){
            Assets::registerFont(*world, name, filePath, pixelSize, sdf);
            return *this;
        }

        App& registerMesh2DPipe(const Graphics2DPipelineConfig& config){
            Assets::registerMesh2DPipe(*world, config);
            return *this;
        }

        App& registerTransparentMesh2DPipe(const TransparentGraphics2DPipelineConfig& config){
            Assets::registerTransparentMesh2DPipe(*world, config);
            return *this;
        }

        App& registerMesh2D(const std::string& name,
            const std::vector<Vertex::Vertex2D>& vertexBuffer, const std::vector<uint32_t>& indexBuffer){
            Assets::registerMesh2DGeometry(*world, name, vertexBuffer, indexBuffer);
            return *this;
        }

        template<typename Shape>
        App& registerShape2D(const std::string& name, const Shape& shape){
            return registerMesh2D(name, shape.getVertices(), shape.getIndices());
        }

        App& registerMultiMeshPipe(const GraphicsPipelineConfig& config){
            Assets::registerMultiMeshPipe(*world, config);
            return *this;
        }

        App& registerTransparentMultiMeshPipe(const TransparentGraphicsPipelineConfig& config){
            Assets::registerTransparentMultiMeshPipe(*world, config);
            return *this;
        }

        App& registerVolumetricMultiMeshPipe(const VolumetricGraphicsPipelineConfig& config){
            Assets::registerVolumetricMultiMeshPipe(*world, config);
            return *this;
        }

        App& registerMultiMeshComputePipe(const ComputePipelineConfig& config){
            Assets::registerMultiMeshComputePipe(*world, config);
            return *this;
        }

        App& registerMesh(const std::string& name, 
            const std::vector<Vertex::Mesh>& vertexBuffer, const std::vector<uint32_t>& indexBuffer,
            const bool keepForNav = false){
            Assets::registerMeshGeometry(*world, name, vertexBuffer, indexBuffer, keepForNav);
            return *this;
        }

        template<typename Shape>
        App& registerShape(const std::string& name, const Shape& shape, const bool keepForNav = false){
            return registerMesh(name, shape.getVertices(), shape.getIndices(), keepForNav);
        }

        App& registerNavGeometry(const std::string& name,
            std::vector<glm::vec3> positions, std::vector<uint32_t> indices,
            const bool isClockwise = false){
            Assets::registerNavGeometry(*world, name, std::move(positions), std::move(indices), isClockwise);
            return *this;
        }

        template<typename Shape>
        App& registerNavShape(const std::string& name, const Shape& shape){
            Assets::registerNavShape(*world, name, shape);
            return *this;
        }

        App& registerTexture(const std::string& name, const std::string& filePath){
            Assets::registerTexture(*world, name, filePath);
            return *this;
        }

        App& registerTexture(CpuTexture&& cpuTexture){
            LU_ASSERT(cpuTexture.name.size() > 0, "App", "registerTexture", "CpuTexture.name must be size bigger zer");
            Core::TextureCpu tex(cpuTexture.width, cpuTexture.height, std::move(cpuTexture.pixels));
            tex.vkFormat = cpuTexture.vkFormat;
            Assets::registerTexture(*world, cpuTexture.name, std::move(tex));
            return *this;
        }

        App& registerTexture(const CpuTexture& cpuTexture){
            LU_ASSERT(cpuTexture.name.size() > 0, "App", "registerTexture", "CpuTexture.name must be size bigger zer");
            Core::TextureCpu tex(cpuTexture.width, cpuTexture.height, cpuTexture.pixels);
            tex.vkFormat = cpuTexture.vkFormat;
            Assets::registerTexture(*world, cpuTexture.name, std::move(tex));
            return *this;
        }

        App& registerTexture(const std::string& name, Core::TextureCpu&& cpuTexture){
            Assets::registerTexture(*world, name, std::move(cpuTexture));
            return *this;
        }

        App& registerTexture(const std::string& name, CpuTexture&& cpuTexture){
            cpuTexture.name = name;
            return registerTexture(std::move(cpuTexture));
        }

        App& loadModel(const std::string& name, const std::string& filePath,
            const std::string& prefix = "Mesh::",
            const std::string& pipelineName = "MeshPipe::Simple",
            const bool keepForNav = false) {
            Assets::loadModel(*world, name, filePath, prefix, pipelineName, keepForNav);
            return *this;
        }

        App& registerSkeletonPipe(const GraphicsPipelineConfig& config){
            Assets::registerSkeletonPipe(*world, config);
            return *this;
        }

        App& registerTransparentSkeletonPipe(const TransparentGraphicsPipelineConfig& config){
            Assets::registerTransparentSkeletonPipe(*world, config);
            return *this;
        }

        App& loadSkeletonModel(const std::string& name, const std::string& filePath,
            const std::string& prefix = "Skeleton::",
            const std::string& pipelineName = "SkeletonPipe::Simple",
            const float bakeFrameRate = 30.0f) {
            Assets::loadSkeletonModel(*world, name, filePath, prefix, pipelineName, bakeFrameRate);
            return *this;
        }

        // Registers the unit quad, 4-shader analytical SDF UI pipelines (Pass 1 crisp + Pass 2 transparent/soft/
        // progress/edge/font), optional default font, and installs the chosen UITheme singleton.
        App& useDefaultUI(const std::string& fontPath = "",
                          const Component::UITheme& theme = UI::Themes::ArcaneObsidian(),
                          const uint32_t fontPixelSize = 48u){
            UI::registerDefaults(*world, fontPath, theme, fontPixelSize);
            return *this;
        }

        // Worker threads of the ECS (animation evaluation is multi threaded). 0 = single threaded.
        App& threads(const int count){
            world->set_threads(count);
            return *this;
        }

        template<typename Module>
        App& importModule(const ModulImportType importType = ModulImportType::enabled){
            moduleFuncs.push_back(
                [importType = std::move(importType)](flecs::world& world){
                    auto modul = world.import<Module>();
                    if(importType == ModulImportType::disabled){
                        modul.disable();
                    }
                }
            );
            return *this;
        }

        template<typename Module>
        App& importLoadingModule(const ModulImportType importType = ModulImportType::enabled){
            loadingModuleFuncs.push_back(
                [importType = std::move(importType)](flecs::world& targetWorld){
                    auto modul = targetWorld.import<Module>();
                    if(importType == ModulImportType::disabled){
                        modul.disable();
                    }
                }
            );
            return *this;
        }

        void run(){

            if (!renderer) {
                renderer = new Core::Renderer(*gameBridge, *loadingBridge, gameSceneConfig_, loadingSceneConfig_);
            }
            if (gamePreEcsRequestsHook_) {
                renderer->getGameScene().setPreEcsRequestsHook(std::move(gamePreEcsRequestsHook_));
            }
            if (gamePreRenderComputeHook_) {
                renderer->getGameScene().setPreRenderComputeHook(
                    std::move(gamePreRenderComputeHook_),
                    std::move(gamePreRenderShutdownHook_));
            }

            Core::FramerateMonitor framerateMonitor;

            // ---- Game World setup ----
            importSharedRenderModules(*world);
            world->import<Module::PhysicsModule>();
            world->import<Module::NavMeshModule>();
            world->import<Module::NavAgentModule>();
            world->import<Module::AIModule>();
            if (mlBridge_) {
                world->set<Component::MLWorldContext>({mlBridge_});
                world->import<Module::MLModule>();
            }

            #ifdef LU_DEBUG
            world->set<flecs::Rest>({});
            world->import<flecs::stats>(); 
            #endif

            Core::SetThreadActiveBridge(gameBridge.get());
            for(auto func : moduleFuncs){
                func(*world);
            }
            moduleFuncs.clear();
            Core::SetThreadActiveBridge(nullptr);

            world->system("Transfer ECS requests to renderer")
                .kind(world->lookup("Lu::Module::EcsRequestPhases::EcsRequestTransfer"))
                .multi_threaded(false)
                .run([](flecs::iter& it){ GetChannel(it.world()).transfer(); });

            // Publish any Register* requests enqueued before run() or inside module constructors
            // so the renderer can process them immediately on frame 0 in strict FIFO order.
            gameBridge->channel.transfer();

            // ---- Loading World setup ----
            importSharedRenderModules(*loadingWorld);

            #ifdef LU_DEBUG
            loadingWorld->set<flecs::Rest>({27751});
            #endif

            const bool hasLoadingModules = !loadingModuleFuncs.empty();
            Core::SetThreadActiveBridge(loadingBridge.get());
            for(auto func : loadingModuleFuncs){
                func(*loadingWorld);
            }
            loadingModuleFuncs.clear();

            loadingWorld->system("Transfer Loading ECS requests to renderer")
                .kind(loadingWorld->lookup("Lu::Module::EcsRequestPhases::EcsRequestTransfer"))
                .multi_threaded(false)
                .run([](flecs::iter& it){ GetChannel(it.world()).transfer(); });

            if (hasLoadingModules) {
                // Prime 2 frames so loadingWorld emits all initial Register*/Create* requests
                // for the Background Render Worker to pre-upload to GPU before the first transition.
                loadingWorld->progress(0.0f);
                loadingWorld->progress(0.0f);
            }
            Core::SetThreadActiveBridge(nullptr);
            loadingBridge->channel.transfer();

            auto runEcsLoop = [&](flecs::world* targetWorld,
                                  Core::WorldRenderBridge* bridge,
                                  bool isLoadingWorld) {
                Core::SetThreadActiveBridge(bridge);
                using Clock = std::chrono::steady_clock;
                const auto targetFrameTime = std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<double>(1.0 / Core::MAX_FRAMES_PER_SECOND_ECS));

                #ifdef _WIN32
                HANDLE hiResTimer = CreateWaitableTimerExW(
                    nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                #endif

                auto nextDeadline = Clock::now();
                while (Core::isRunning.load(std::memory_order_relaxed)) {
                    if (isLoadingWorld &&
                        GetRenderMode().load(std::memory_order_acquire) != RenderMode::Loading &&
                        bridge->worldActions.empty()) {
                        auto& ts = Core::GetTransitionState();
                        std::unique_lock<std::mutex> lock(ts.loadingEcsWakeMutex);
                        ts.loadingEcsWakeCv.wait_for(lock, std::chrono::milliseconds(16), [&]() {
                            return !Core::isRunning.load(std::memory_order_relaxed) ||
                                GetRenderMode().load(std::memory_order_acquire) == RenderMode::Loading ||
                                !bridge->worldActions.empty();
                        });
                        nextDeadline = Clock::now();
                        continue;
                    }

                    if (!isLoadingWorld &&
                        GetRenderMode().load(std::memory_order_acquire) == RenderMode::Loading) {
                        bridge->worldActions.drainAndRun(*targetWorld);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        nextDeadline = Clock::now();
                        continue;
                    }

                    nextDeadline += targetFrameTime;

                    bridge->worldActions.drainAndRun(*targetWorld);
                    if(!targetWorld->progress()){
                        break;
                    }
                    if (!isLoadingWorld) {
                        framerateMonitor.recordEcsFrame();
                    }

                    const auto now = Clock::now();
                    if (now > nextDeadline + targetFrameTime) {
                        nextDeadline = now;
                        continue;
                    }

                    const auto spinMargin = std::chrono::microseconds(600);
                    if (now + spinMargin < nextDeadline) {
                        const auto sleepDuration = (nextDeadline - now) - spinMargin;
                        #ifdef _WIN32
                        if (hiResTimer) {
                            const auto hundredNs = std::chrono::duration_cast<std::chrono::nanoseconds>(sleepDuration).count() / 100;
                            if (hundredNs > 0) {
                                LARGE_INTEGER li{};
                                li.QuadPart = -hundredNs;
                                SetWaitableTimer(hiResTimer, &li, 0, nullptr, nullptr, FALSE);
                                WaitForSingleObject(hiResTimer, INFINITE);
                            }
                        } else {
                            std::this_thread::sleep_for(sleepDuration);
                        }
                        #else
                        std::this_thread::sleep_for(sleepDuration);
                        #endif
                    }
                    while (Clock::now() < nextDeadline) {
                        std::this_thread::yield();
                    }
                }

                #ifdef _WIN32
                if (hiResTimer) {
                    CloseHandle(hiResTimer);
                }
                #endif
                
                if (!isLoadingWorld && Core::isRunning.load(std::memory_order_relaxed)) {
                    Core::isRunning.store(false, std::memory_order_relaxed);
                    Core::GetTransitionState().notifyLoadingEcs();
                }
                Core::SetThreadActiveBridge(nullptr);
            };

            // Thread 3: Game ECS thread
            std::thread ecsThread([&](){
                runEcsLoop(world, gameBridge.get(), /*isLoadingWorld=*/false);
            });

            // Thread 4: Loading ECS thread
            std::thread loadingEcsThread([&](){
                runEcsLoop(loadingWorld, loadingBridge.get(), /*isLoadingWorld=*/true);
            });

            // Threads 1 & 2: Active Render thread (main/GLFW) + Background Render Worker thread
            renderer->run(framerateMonitor);

            Core::GetTransitionState().notifyLoadingEcs();
            ecsThread.join();
            loadingEcsThread.join();
        }
    };
}
