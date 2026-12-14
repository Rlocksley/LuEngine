cmake_minimum_required(VERSION 3.16.3)

project(LuFlora LANGUAGES CXX)

add_library(lu_flora STATIC
    Flora.hpp
    Flora.cpp
    FloraTypes.hpp
    FloraSplineTube.hpp
    FloraFoliageCards.hpp
    FloraTreeGrammar.hpp
    FloraSpecies.hpp
    FloraRocks.hpp
    FloraCliffs.hpp
    FloraPlants.hpp
    FloraGrass.hpp
    FloraWindField.hpp
    FloraInteraction.hpp
    FloraLod.hpp
    FloraSkeletonBuilder.hpp
    FloraBiome.hpp
)

target_include_directories(lu_flora PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ../core
    ../proctex
)

target_link_libraries(lu_flora PUBLIC
    Vulkan::Vulkan
    glm::glm
    flecs::flecs
    lu_core
    lu_proctex
)
