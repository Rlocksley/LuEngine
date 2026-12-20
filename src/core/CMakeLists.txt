cmake_minimum_required(VERSION 3.16.3)

project(LU)

add_library(lu_core STATIC
Allocator.hpp
Allocator.cpp
Command.hpp
Command.cpp
Buffer.hpp
Buffer.cpp
Constant.hpp
Core.hpp
Core.cpp
DescriptorPool.hpp
DescriptorPool.cpp
Device.hpp
Device.cpp
Fence.hpp
Fence.cpp
Framebuffers.hpp
Framebuffers.cpp
DepthMaps.hpp
DepthMaps.cpp
Global.hpp
Image.hpp
Image.cpp
Texture.hpp
Texture.cpp
Input.hpp
Input.cpp
Instance.hpp
Instance.cpp
PhysicalDevice.hpp
PhysicalDevice.cpp
Queue.hpp
Queue.cpp
Semaphore.hpp
Semaphore.cpp
Shader.hpp
Shader.cpp
Surface.hpp
Surface.cpp
Swapchain.hpp
Swapchain.cpp
Time.hpp
Time.cpp
Vertex.hpp
Window.hpp
Window.cpp
Renderer.hpp
Renderer.cpp
RenderSceneConfig.hpp
LodBuilder.hpp
LodPackage.hpp
RenderScene.hpp
RenderScene.cpp
PipelineConfig.hpp
PipelineBase.hpp
PipelineBase.cpp
DescriptorSet.hpp
DescriptorSet.cpp
GraphicsPipeline.hpp
GraphicsPipeline.cpp
ComputePipeline.hpp
ComputePipeline.cpp
CameraPackage.hpp
CameraPackage.cpp
TransformPackage.hpp
MeshPackage.hpp
ShadowRectPacker.hpp
ShadowPackage.hpp
ShadowPackage.cpp
OitPackage.hpp
PostProcessPackage.hpp
SkeletonPackage.hpp
AnimationLibrary.hpp
TripleBuffer.hpp
TripleBuffers.hpp
Channel.hpp
DeferredDeletionQueue.hpp
WorldRenderBridge.hpp
TransitionState.hpp
LevelTransition.hpp
ResourceHelpers.hpp
ModelLoader.hpp
Camera2DData.hpp
Camera2DPackage.hpp
Transform2DPackage.hpp
Clip2DPackage.hpp
FontPackage.hpp
FontPackage.cpp
FontAtlas.hpp
FontAtlas.cpp
FontMetricsRegistry.hpp
TextPackage.hpp
Mesh2DPackage.hpp
Transparent2DPackage.hpp
WorldUIPackage.hpp
WorldUIPackage.cpp
TextLayout.hpp
)

target_link_libraries(lu_core PUBLIC
    # External dependencies
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW3
    flecs::flecs
    assimp::assimp  # The imported target for Assimp
    Freetype::Freetype  # glyph rasterization (FontPackage)
    meshoptimizer::meshoptimizer  # automatic LOD generation (LodBuilder)
)
