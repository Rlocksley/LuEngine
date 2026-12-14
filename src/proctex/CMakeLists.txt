cmake_minimum_required(VERSION 3.16.3)

project(LuProcTex LANGUAGES CXX)

add_library(lu_proctex STATIC
    ProcTex.hpp
    ProcTex.cpp
    ProcTexTypes.hpp
    ProcTexNoise.hpp
    ProcTexOps.hpp
    ProcTexBotanical.hpp
    ProcTexPresets.hpp
    ProcTexBridge.hpp
)

target_include_directories(lu_proctex PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ../core
)

target_link_libraries(lu_proctex PUBLIC
    Vulkan::Vulkan
    glm::glm
    flecs::flecs
    lu_core
)
