#pragma once

#include <cstdint>
#include <string>

namespace eg::editor {

// One frame's display information for the ImGui platform backend.
struct UiFrameInput {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float deltaSeconds = 0.0F;
};

// ImGui platform integration owned by the editor host. The Windows Diligent
// renderer owns its own ImGui backends today and does not use this; hosts
// whose renderer does not own ImGui drive this instead (the GLFW backend on
// Linux, the null backend in headless runs).
class IUiBackend {
public:
    virtual ~IUiBackend() = default;

    // The ImGui context must already exist. backendWindow is the windowing
    // library's window object (GLFWwindow* today), or null when unused.
    virtual bool Initialize(void* backendWindow, std::string& error) = 0;
    // Feeds platform input and display size; called before the renderer's
    // BeginUiFrame. Does not call ImGui::NewFrame (the host does it when the
    // renderer has no ImGui integration).
    virtual void NewFrame(const UiFrameInput& input) = 0;
    // Finalizes the ImGui frame; a renderer backend may submit draw data here.
    virtual void Render() = 0;
    virtual void Shutdown() = 0;
};

} // namespace eg::editor
