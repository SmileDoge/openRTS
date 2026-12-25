#pragma once

// Included ahead of ImGui's GLFW side (CMakeLists.txt, openrts_imgui; the
// library's source stays as it is). It says every frame whether its window
// lets the mouse through, and GLFW sets the window's style anew each time:
// on Windows some 0.1 ms a frame in the messages of a style's change. Here
// only a change is said.

#include <GLFW/glfw3.h>

inline void openrts_set_window_attrib(GLFWwindow* window, const int attribute, const int value) {
#ifdef GLFW_MOUSE_PASSTHROUGH
    if (attribute == GLFW_MOUSE_PASSTHROUGH && glfwGetWindowAttrib(window, attribute) == value) return;
#endif
    glfwSetWindowAttrib(window, attribute, value);
}
#define glfwSetWindowAttrib openrts_set_window_attrib
