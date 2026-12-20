# LCA Example 1/CMakeLists.txt

# Set the minimum required version of CMake.
cmake_minimum_required(VERSION 3.15)

# Define the project name, version, and language. This will be the name of the .sln file.
project(LCA VERSION 1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
find_package(flecs REQUIRED)
# --- Build The Main Executable ---
# Define the main executable target, "LCA Example 1".
add_executable(lu_example1 main3.cpp)

# --- Link All Libraries ---
# Link LCA Example 1 against all the libraries it needs. Modern CMake uses imported targets
# (like Vulkan::Vulkan, glm::glm, glfw) which also handle include directories automatically.
target_include_directories(lu_example1 PUBLIC ../src/core  ../src/shape ../src/app ../src/shape)

target_link_libraries(lu_example1 PRIVATE
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW
    lu_core
    lu_shape
    lu_app
    flecs::flecs
)

add_executable(lu_example4 flora_section5_biome.cpp)
target_include_directories(lu_example4 PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/proctex ../src/flora)
target_link_libraries(lu_example4 PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_physics
    lu_component
    lu_module
    lu_proctex
    lu_flora
    flecs::flecs
)

add_executable(lu_example20 main20.cpp)
target_include_directories(lu_example20 PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component)
target_link_libraries(lu_example20 PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_physics
    lu_component
    flecs::flecs
)

add_executable(lu_example21 main21.cpp)
target_include_directories(lu_example21 PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component)
target_link_libraries(lu_example21 PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_physics
    lu_component
    flecs::flecs
)

add_executable(lu_shadow2_sec6_256_benchmark main_shadow2_sec6_256_benchmark.cpp)
target_include_directories(lu_shadow2_sec6_256_benchmark PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module)
target_link_libraries(lu_shadow2_sec6_256_benchmark PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_physics
    lu_component
    lu_module
    flecs::flecs
)

add_executable(lu_ml_sec1_tensor_vis ml_sec1_tensor_vis.cpp)
target_include_directories(lu_ml_sec1_tensor_vis PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/ml)
target_link_libraries(lu_ml_sec1_tensor_vis PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_ml
    lu_component
    lu_module
    flecs::flecs
)

add_executable(lu_ml_sec2_graph_runtime ml_sec2_graph_runtime.cpp)
target_include_directories(lu_ml_sec2_graph_runtime PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/ml)
target_link_libraries(lu_ml_sec2_graph_runtime PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_ml
    lu_component
    lu_module
    flecs::flecs
)

add_executable(lu_ml_sec3_mlp_playground ml_sec3_mlp_playground.cpp)
target_include_directories(lu_ml_sec3_mlp_playground PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/ml)
target_link_libraries(lu_ml_sec3_mlp_playground PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_ml
    lu_component
    lu_module
    flecs::flecs
)

add_executable(lu_ml_sec4_cnn_filters ml_sec4_cnn_filters.cpp)
target_include_directories(lu_ml_sec4_cnn_filters PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/ml)
target_link_libraries(lu_ml_sec4_cnn_filters PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_ml
    lu_component
    lu_module
    flecs::flecs
)

add_executable(lu_ml_sec5_lenet_studio ml_sec5_lenet_studio.cpp)
target_include_directories(lu_ml_sec5_lenet_studio PUBLIC ../src/core ../src/shape ../src/app ../src/physics ../src ../src/component ../src/module ../src/ml)
target_link_libraries(lu_ml_sec5_lenet_studio PRIVATE
    Vulkan::Vulkan
    glm::glm
    glfw
    lu_core
    lu_shape
    lu_app
    lu_ml
    lu_component
    lu_module
    flecs::flecs
)
