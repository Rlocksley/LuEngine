cmake_minimum_required(VERSION 3.16.3)

project(LCA)

add_library(lu_module STATIC
Module.cpp
ClickBox2DModule.hpp
UIModule.hpp
UIThemeModule.hpp
UIAnchorModule.hpp
UIFocusModule.hpp
UITweenModule.hpp
UIPanelModule.hpp
UILabelModule.hpp
UIButtonModule.hpp
UIToggleModule.hpp
UISliderModule.hpp
UIGaugeModule.hpp
UITextInputModule.hpp
UIDropdownModule.hpp
UIKeybindCaptureModule.hpp
UIStackModule.hpp
UIScrollListModule.hpp
UIScrollMatrixModule.hpp
UITabContainerModule.hpp
UICollapsibleModule.hpp
UITableModule.hpp
UIWindowModule.hpp
UIPopupModule.hpp
UITooltipModule.hpp
UIToastStackModule.hpp
UICanvasModule.hpp
UIGraphEdgeModule.hpp
UIDragDropModule.hpp
)

target_include_directories(lu_module PUBLIC ../core ../component)
target_link_libraries(lu_module PUBLIC
    # External dependencies
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW
    lu_core
    lu_component
)
