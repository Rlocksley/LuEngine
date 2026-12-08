cmake_minimum_required(VERSION 3.16.3)

project(LuAI)

add_library(lu_ai STATIC
    AIBlackboard.hpp
    AIComponents.hpp
    AIPerception.hpp
    AIGraph.hpp
    AIBrain.hpp
    AITactics.hpp
    AIDebugModule.hpp
    AIModule.hpp
    AI.cpp
)

target_include_directories(lu_ai PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ../core
    ../physics
    ../navigation
)

target_link_libraries(lu_ai PUBLIC
    lu_core
    lu_physics
    lu_navigation
    glm::glm
    flecs::flecs
)
