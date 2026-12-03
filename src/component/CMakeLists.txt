cmake_minimum_required(VERSION 3.16.3)

project(LCA)

add_library(lu_component STATIC
Component.cpp
FlyingCamera.hpp
CharacterCamera.hpp
ClickBox2D.hpp
UITheme.hpp
UIAnchor.hpp
UIFocus.hpp
UITween.hpp
UIPanel.hpp
UILabel.hpp
UIButton.hpp
UIToggle.hpp
UISlider.hpp
UIGauge.hpp
UITextInput.hpp
UIDropdown.hpp
UIKeybindCapture.hpp
UIStack.hpp
UIScrollList.hpp
UIScrollMatrix.hpp
UITabContainer.hpp
UICollapsible.hpp
UITable.hpp
UIWindow.hpp
UIPopup.hpp
UITooltip.hpp
UIToastStack.hpp
UICanvas.hpp
UIGraphEdge.hpp
UIDragDrop.hpp
)

target_include_directories(lu_component PUBLIC ../core)
target_link_libraries(lu_component PUBLIC
    # External dependencies
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW
    lu_core
)
