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
#include "AssetManager.hpp"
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
#include "Channel.hpp"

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
        Core::Renderer* renderer;
        flecs::world* world;

        std::vector<std::function<void(flecs::world&)>> moduleFuncs;

    public:
        App(const std::string& windowTitle, 
            bool fullscreen = false,
            const uint32_t windowWidth = 1000, const uint32_t windowHeight = 700,
            const VkSampleCountFlagBits vkSampleCountFlagBits = VK_SAMPLE_COUNT_4_BIT
        ) {
            Core::windowTitle = windowTitle;
            Core::windowWidth = windowWidth;
            Core::windowHeight = windowHeight;
            Core::fullscreen = fullscreen;
            Core::vkSampleCountFlagBits = vkSampleCountFlagBits; 
            Core::createCore();

            renderer = new Core::Renderer();
            world = new flecs::world();
            Core::GetAssetManager().set(renderer, world);
        }

        ~App(){
            Core::GetAssetManager().set(nullptr, nullptr);
            delete world;
            delete renderer;
            Core::destroyCore();
        }

        App& registerMeshPipe(const GraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerMeshPipe", "GraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerMeshPipe", "GraphicsPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerMeshPipe", "Entity with name: " + config.name + " already exists");
            
            renderer->createMeshPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        App& registerTransparentMeshPipe(const TransparentGraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerTransparentMeshPipe", "TransparentGraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerTransparentMeshPipe", "TransparentGraphicsPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerTransparentMeshPipe", "Entity with name: " + config.name + " already exists");

            renderer->createTransparentMeshPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        // Transparent pipeline for 2D text (vertex shader: shader/font_basic.vert, fragment shader: shader/font_basic.frag).
        // config.capacity = maximum number of glyphs this pipeline draws per frame.
        // Rendered in Pass 2 sorted back-to-front by Transform2D::positionZ (interleaved with transparent Mesh2D pipelines).
        // Recommended: cullMode = VK_CULL_MODE_NONE.
        App& registerFontPipe(const TransparentGraphics2DPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerFontPipe", "TransparentGraphics2DPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerFontPipe", "TransparentGraphics2DPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerFontPipe", "Entity with name: " + config.name + " already exists");

            renderer->createFontPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        // Rasterizes a font with FreeType into an atlas texture. The entity `config.name` is what
        // Component::Text::font refers to; the atlas is the texture entity "<name>::Atlas".
        App& registerFont(const FontConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerFont", "FontConfig.name must be size bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerFont", "Entity with name: " + config.name + " already exists");
            const std::string atlasName = config.name + "::Atlas";
            LU_ASSERT(!world->lookup(atlasName.c_str()), "App", "registerFont", "Entity with name: " + atlasName + " already exists");

            renderer->createFont(world->entity(config.name.c_str()).id(), world->entity(atlasName.c_str()).id(), config);

            return *this;
        }

        App& registerFont(const std::string& name, const std::string& filePath,
            const uint32_t pixelSize = 48, const bool sdf = true){
            FontConfig config;
            config.name = name;
            config.filePath = filePath;
            config.pixelSize = pixelSize;
            config.sdf = sdf;
            return registerFont(config);
        }

        // Non-transparent (opaque / alpha-to-coverage) pipeline for 2D meshes (GUI): GraphicsPipeline<Vertex::Vertex2D>.
        // Set 0 of the shaders: binding 0 Camera2D (uniform), 1 Transform2D buffer, 2 Mesh2D buffer, 3 the global texture array,
        // 4 Clip2D buffer (see Mesh2DPackage.hpp). config.capacity = maximum number of Mesh2D this pipeline draws per frame.
        App& registerMesh2DPipe(const Graphics2DPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerMesh2DPipe", "Graphics2DPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerMesh2DPipe", "Graphics2DPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerMesh2DPipe", "Entity with name: " + config.name + " already exists");

            renderer->createMesh2DPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        // Transparent (blended, depth-write-off) pipeline for 2D meshes (soft glows, shadows, translucent panels, scrims).
        // Rendered in Pass 2 sorted back-to-front by Transform2D::positionZ (interleaved with Font pipelines).
        App& registerTransparentMesh2DPipe(const TransparentGraphics2DPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerTransparentMesh2DPipe", "TransparentGraphics2DPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerTransparentMesh2DPipe", "TransparentGraphics2DPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerTransparentMesh2DPipe", "Entity with name: " + config.name + " already exists");

            renderer->createTransparentMesh2DPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        // Registers 2D geometry (vertices in local pixels). The entity `name` is what Component::Mesh2D::mesh refers to.
        App& registerMesh2D(const std::string& name,
            const std::vector<Vertex::Vertex2D>& vertexBuffer, const std::vector<uint32_t>& indexBuffer){
            LU_ASSERT(name.size() > 0, "App", "registerMesh2D", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerMesh2D", "Entity with name: " + name + " already exists");

            renderer->createMesh2DGeometry(world->entity(name.c_str()).id(), vertexBuffer, indexBuffer);

            return *this;
        }

        // registerShape2D("Mesh2D::Rect", Shape2D::Rectangle{.size = glm::vec2(200, 80)}) - see shape/Shape2D.hpp
        template<typename Shape>
        App& registerShape2D(const std::string& name, const Shape& shape){
            return registerMesh2D(name, shape.getVertices(), shape.getIndices());
        }

        App& registerMultiMeshPipe(const GraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerMultiMeshPipe", "GraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerMultiMeshPipe", "Entity with name: " + config.name + " already exists");
        
            renderer->createMultiMeshPipe(world->entity(config.name.c_str()).id(), config);
        
            return *this;
        }

        App& registerTransparentMultiMeshPipe(const TransparentGraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerTransparentMultiMeshPipe", "TransparentGraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerTransparentMultiMeshPipe", "Entity with name: " + config.name + " already exists");

            renderer->createTransparentMultiMeshPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        App& registerMultiMeshComputePipe(const ComputePipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerMultiMeshComputePipe", "ComputePipelineConfig.name must be size bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerMultiMeshComputePipe", "Entity with name: " + config.name + " already exists");
        
            renderer->createMultiMeshComputePipe(world->entity(config.name.c_str()).id(), config);
        
            return *this;
        }

        App& registerMesh(const std::string& name, 
            const std::vector<Vertex::Mesh>& vertexBuffer, const std::vector<uint32_t>& indexBuffer,
            const bool keepForNav = false){
            LU_ASSERT(name.size() > 0, "App", "registerMeshGeometry", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerMeshGeometry", "Entity with name: " + name + " already exists");
            
            const flecs::entity geometry = world->entity(name.c_str());
            renderer->createMeshGeometry(geometry.id(), vertexBuffer, indexBuffer);
            if (keepForNav) {
                geometry.set<Component::CpuMeshGeometry>({
                    Core::NavSourceMesh::fromVertices(vertexBuffer, indexBuffer),
                    /*isClockwise=*/true
                });
            }
            
            return *this;
        }

        template<typename Shape>
        App& registerShape(const std::string& name, const Shape& shape, const bool keepForNav = false){
            return registerMesh(name, shape.getVertices(), shape.getIndices(), keepForNav);
        }

        // Registers invisible CPU-only geometry for Recast/Detour NavMesh baking (never uploaded to Vulkan).
        App& registerNavGeometry(const std::string& name,
            std::vector<glm::vec3> positions, std::vector<uint32_t> indices,
            const bool isClockwise = false){
            LU_ASSERT(name.size() > 0, "App", "registerNavGeometry", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerNavGeometry", "Entity with name: " + name + " already exists");

            world->entity(name.c_str()).set<Component::CpuMeshGeometry>({
                Core::NavSourceMesh::fromPositions(std::move(positions), std::move(indices)),
                isClockwise
            });
            return *this;
        }

        // Registers a Shape::* (e.g. Shape::Cube) as invisible CPU-only navigation geometry.
        template<typename Shape>
        App& registerNavShape(const std::string& name, const Shape& shape){
            LU_ASSERT(name.size() > 0, "App", "registerNavShape", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerNavShape", "Entity with name: " + name + " already exists");

            world->entity(name.c_str()).set<Component::CpuMeshGeometry>({
                Core::NavSourceMesh::fromVertices(shape.getVertices(), shape.getIndices()),
                /*isClockwise=*/true
            });
            return *this;
        }

        App& registerTexture(const std::string& name, const std::string& filePath){
            LU_ASSERT(name.size() > 0, "App", "registerTexture", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerTexture", "Entity with name: " + name + " already exists");
            
            renderer->createTexture(world->entity(name.c_str()).id(), filePath);

            return *this;
        }

        App& registerTexture(CpuTexture&& cpuTexture){
            LU_ASSERT(cpuTexture.name.size() > 0, "App", "registerTexture", "CpuTexture.name must be size bigger zer");
            LU_ASSERT(!world->lookup(cpuTexture.name.c_str()), "App", "registerTexture", "Entity with name: " + cpuTexture.name + " already exists");

            Core::TextureCpu tex(cpuTexture.width, cpuTexture.height, std::move(cpuTexture.pixels));
            tex.vkFormat = cpuTexture.vkFormat;
            renderer->createTexture(world->entity(cpuTexture.name.c_str()).id(), std::move(tex));

            return *this;
        }

        App& registerTexture(const CpuTexture& cpuTexture){
            LU_ASSERT(cpuTexture.name.size() > 0, "App", "registerTexture", "CpuTexture.name must be size bigger zer");
            LU_ASSERT(!world->lookup(cpuTexture.name.c_str()), "App", "registerTexture", "Entity with name: " + cpuTexture.name + " already exists");

            Core::TextureCpu tex(cpuTexture.width, cpuTexture.height, cpuTexture.pixels);
            tex.vkFormat = cpuTexture.vkFormat;
            renderer->createTexture(world->entity(cpuTexture.name.c_str()).id(), std::move(tex));

            return *this;
        }

        App& registerTexture(const std::string& name, Core::TextureCpu&& cpuTexture){
            LU_ASSERT(name.size() > 0, "App", "registerTexture", "name must be size bigger zer");
            LU_ASSERT(!world->lookup(name.c_str()), "App", "registerTexture", "Entity with name: " + name + " already exists");

            renderer->createTexture(world->entity(name.c_str()).id(), std::move(cpuTexture));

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
            Core::GetAssetManager().loadModel(name, filePath, prefix, pipelineName, keepForNav);
            return *this;
        }

        // Pipeline for skinned meshes (vertex shader: shader/skeleton_basic.vert, see Vertex::Skeleton).
        App& registerSkeletonPipe(const GraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerSkeletonPipe", "GraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerSkeletonPipe", "GraphicsPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerSkeletonPipe", "Entity with name: " + config.name + " already exists");

            renderer->createSkeletonPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        App& registerTransparentSkeletonPipe(const TransparentGraphicsPipelineConfig& config){
            LU_ASSERT(config.name.size() > 0, "App", "registerTransparentSkeletonPipe", "TransparentGraphicsPipelineConfig.name must be size bigger 0");
            LU_ASSERT(config.capacity > 0, "App", "registerTransparentSkeletonPipe", "TransparentGraphicsPipelineConfig::capacity must be bigger 0");
            LU_ASSERT(!world->lookup(config.name.c_str()), "App", "registerTransparentSkeletonPipe", "Entity with name: " + config.name + " already exists");

            renderer->createTransparentSkeletonPipe(world->entity(config.name.c_str()).id(), config);

            return *this;
        }

        // Skinned model -> skeleton asset, baked animation clips ("<name>::<clip>") and the prefab "<prefix><name>".
        App& loadSkeletonModel(const std::string& name, const std::string& filePath,
            const std::string& prefix = "Skeleton::",
            const std::string& pipelineName = "SkeletonPipe::Simple",
            const float bakeFrameRate = 30.0f) {
            Core::GetAssetManager().loadSkeletonModel(name, filePath, prefix, pipelineName, bakeFrameRate);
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

            world->system("Transfer ECS requests to renderer")
                .kind(world->lookup("Lu::Module::EcsRequestPhases::EcsRequestTransfer"))
                .multi_threaded(false)
                .each([](){ GetChannel().transfer(); });

            // flecs ecs thread
            std::thread ecsThread([&](){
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
            });

            //render thread
            renderer->run(framerateMonitor);

            ecsThread.join();
        }
    };
}
