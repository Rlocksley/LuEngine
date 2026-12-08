cmake_minimum_required(VERSION 3.16.3)

project(LuNavigation)

add_library(lu_navigation STATIC
    Navigation.hpp
    Navigation.cpp
    NavGeometry.hpp
    NavGeometry.cpp
    NavBuilder.hpp
    NavBuilder.cpp
    NavPathfinder.hpp
    NavPathfinder.cpp
    NavComponents.hpp
    NavMeshModule.hpp
    NavAgentModule.hpp
    NavDebugModule.hpp
)

target_include_directories(lu_navigation PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ../core
    ../physics
)

target_link_libraries(lu_navigation PUBLIC
    lu_core
    lu_physics
    glm::glm
    flecs::flecs
    RecastNavigation::Recast
    RecastNavigation::Detour
    RecastNavigation::DetourCrowd
    RecastNavigation::DetourTileCache
)
