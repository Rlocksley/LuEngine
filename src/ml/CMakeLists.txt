cmake_minimum_required(VERSION 3.16.3)

project(LU_ML)

add_library(lu_ml STATIC
    MLDeviceCapabilities.hpp
    MLDeviceCapabilities.cpp
    MLTensor.hpp
    MLTensor.cpp
    MLTensorTransfer.hpp
    MLTensorTransfer.cpp
    MLFunctionalTypes.hpp
    MLOperator.hpp
    MLOperator.cpp
    MLGraph.hpp
    MLGraph.cpp
    MLBarrierPlanner.hpp
    MLBarrierPlanner.cpp
    MLFunctionSpace.hpp
    MLFunctionSpace.cpp
    MLBridge.hpp
    MLPackage.hpp
    MLPackage.cpp
    MLModule.hpp
    MLModule.cpp
    MLCoreOps.hpp
    MLCoreOps.cpp
    MLConvOps.hpp
    MLConvOps.cpp
    MLDescentFlows.hpp
    MLDescentFlows.cpp
    MLAdjoint.hpp
    MLAdjoint.cpp
    MLLeNet.hpp
    MLLeNet.cpp
    MLProceduralGlyphs.hpp
    MLProceduralGlyphs.cpp
)

target_include_directories(lu_ml PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ../core
)

target_link_libraries(lu_ml PUBLIC
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    flecs::flecs
)
