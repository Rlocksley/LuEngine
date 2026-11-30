cmake_minimum_required(VERSION 3.16.3)

project(LCA)

add_library(lu_component STATIC
Component.cpp
UICore.hpp
UIDisplay.hpp
UIWindow.hpp
UIButton.hpp
UIScrollList.hpp
UIScrollMatrix.hpp
UIDragDrop.hpp
UITextInput.hpp
ClickBox2D.hpp
Toggle.hpp
Slider.hpp
TextInput.hpp
Dropdown.hpp
ScrollView.hpp
ScrollBar.hpp
TabView.hpp
FlyingCamera.hpp
CharacterCamera.hpp
)

target_include_directories(lu_component PUBLIC ../core)
target_link_libraries(lu_component PUBLIC
    # External dependencies
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW
    lu_core
)
