#include <eg/editor/GlfwUiBackend.hpp>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>

namespace eg::editor {

bool GlfwUiBackend::Initialize(void* backendWindow, std::string& error)
{
    if (backendWindow == nullptr) {
        error = "the GLFW window is missing";
        return false;
    }
    // Installs the GLFW input callbacks and chains to the ones already
    // registered by the platform (raw mouse deltas, event counters).
    if (!ImGui_ImplGlfw_InitForOther(static_cast<GLFWwindow*>(backendWindow), true)) {
        error = "ImGui_ImplGlfw_InitForOther failed";
        return false;
    }
    return true;
}

void GlfwUiBackend::NewFrame(const UiFrameInput&)
{
    // Platform input and display size only; ImGui::NewFrame belongs to the
    // renderer-owned Diligent integration.
    ImGui_ImplGlfw_NewFrame();
}

void GlfwUiBackend::Render()
{
    // The Diligent ImGui integration renders the draw data in the renderer.
}

void GlfwUiBackend::Shutdown()
{
    ImGui_ImplGlfw_Shutdown();
}

} // namespace eg::editor
