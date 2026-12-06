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
UIPopup.hpp
UIWindow.hpp
UITooltip.hpp
UIDropdown.hpp
UITabContainer.hpp
UICollapsible.hpp
UIStack.hpp
UIPanel.hpp
UILabel.hpp
UIButton.hpp
UIToggle.hpp
UISlider.hpp
UIGauge.hpp
UIKeybindCapture.hpp
UIScrollList.hpp
UIScrollMatrix.hpp
UIMultiLineTextField.hpp
UIDragDrop.hpp
UITextInput.hpp
UIToastStack.hpp
UIGraphTopology.hpp
UICanvas.hpp
UIGraphEdge.hpp
UISkillTree.hpp
UIDrawer.hpp
UISplitPane.hpp
UITable.hpp
UITreeView.hpp
UITechTree.hpp
)

target_include_directories(lu_component PUBLIC ../core)
target_link_libraries(lu_component PUBLIC
    # External dependencies
    Vulkan::Vulkan  # The imported target for Vulkan
    glm::glm        # The imported target for GLM
    glfw            # The imported target for GLFW
    lu_core
)
