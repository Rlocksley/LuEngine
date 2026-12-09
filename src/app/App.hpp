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
#include "modul/EcsRequestPhaseModule.hpp"
#include "modul/TransformModule.hpp"
#include "modul/Transform2DModule.hpp"
#include "ClickBox2DModule.hpp"
#include "UIModule.hpp"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "AIModule.hpp"
#include "component/Mesh.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "component/Skeleton.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "PipelineConfig.hpp"
#include "Exit.hpp"
#include "WorldRenderBridge.hpp"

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
        Core::Renderer* renderer;
        flecs::world* world;

        std::vector<std::function<void(flecs::world&)>> moduleFuncs;

    public:
        App(const std::string& windowTitle, 
            bool fullscreen = false,
            const uint32_t windowWidth = 1000, const uint32_t windowHeight = 700,
            const VkSampleCountFlagBits vkSampleCountFlagBits = VK_SAMPLE_COUNT_4_BIT,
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

            renderer = new Core::Renderer(*gameBridge, *loadingBridge, gameSceneConfig, loadingSceneConfig);
            world = new flecs::world();
            Core::AttachWorldBridge(*world, *gameBridge);
        }

        ~App(){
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

        void run(){

            Core::FramerateMonitor framerateMonitor;

            world->import<Module::EcsRequestPhases>();
            
            world->import<Module::Transform>();
            world->import<Module::TransformGpu>();
            world->import<Module::Mesh>();
            world->import<Module::Skeleton>();
            world->import<Module::AnimationStateMachine>();
            world->import<Module::MultiMeshGpu>();
            world->import<Module::Material>();
            world->import<Module::Light>();
            world->import<Module::InputState>();
            world->import<Module::Transform2D>();
            world->import<Module::Transform2DGpu>();
            world->import<Module::Clip2D>();
            world->import<Module::Camera2D>();
            world->import<Module::Text2D>();
            world->import<Module::Mesh2D>();
            world->import<Module::ClickBox2D>();
            world->import<Module::UIModule>();
            world->import<Module::PhysicsModule>();
            world->import<Module::NavMeshModule>();
            world->import<Module::NavAgentModule>();
            world->import<Module::AIModule>();

            #ifdef LU_DEBUG
            // 1. Enable the embedded REST API server (runs on default port 27750)
            world->set<flecs::Rest>({});

             // 1. Optional: Import the statistics module to gather performance profiling
            world->import<flecs::stats>(); 
            #endif


            for(auto func : moduleFuncs){
                func(*world);
            }
            moduleFuncs.clear();

            // Publish any Register* requests enqueued before run() or inside module constructors
            // so the renderer can process them immediately on frame 0 in strict FIFO order.
            gameBridge->channel.transfer();

            world->system("Transfer ECS requests to renderer")
                .kind(world->lookup("Lu::Module::EcsRequestPhases::EcsRequestTransfer"))
                .multi_threaded(false)
                .run([](flecs::iter& it){ GetChannel(it.world()).transfer(); });

            // flecs ecs thread
            std::thread ecsThread([&](){
                Core::SetThreadActiveBridge(gameBridge.get());
                using Clock = std::chrono::steady_clock;
                const auto targetFrameTime = std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<double>(1.0 / Core::MAX_FRAMES_PER_SECOND_ECS));

                #ifdef _WIN32
                HANDLE hiResTimer = CreateWaitableTimerExW(
                    nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                #endif

                auto nextDeadline = Clock::now();
                while (Core::isRunning.load(std::memory_order_relaxed)) {
                    nextDeadline += targetFrameTime;

                    gameBridge->outOfEcsLambdas.drainAndRun(*world);
                    if(!world->progress()){
                        break;
                    }
                    framerateMonitor.recordEcsFrame();

                    const auto now = Clock::now();
                    if (now > nextDeadline + targetFrameTime) {
                        // Fell behind (e.g. heavy load / breakpoint); resync without burst catch-up.
                        nextDeadline = now;
                        continue;
                    }

                    // Hybrid high-resolution sleep + short yield spin to avoid Windows' 15.6ms sleep_for granularity.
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
                
                if(Core::isRunning.load(std::memory_order_relaxed)){
                    Core::isRunning.store(false, std::memory_order_relaxed);
                }
                Core::SetThreadActiveBridge(nullptr);
            });

            //render thread
            renderer->run(framerateMonitor);

            ecsThread.join();
        }
    };
}
