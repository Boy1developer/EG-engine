#pragma once

#include <eg/editor/IUiBackend.hpp>

namespace eg::editor {

// Dear ImGui platform backend on GLFW: keyboard, mouse and display size come
// from the window. On Linux the renderer owns ImGui::NewFrame (the Diligent
// integration), so NewFrame here only feeds the platform input and Render
// does nothing - the renderer presents the draw data.
class GlfwUiBackend final : public IUiBackend {
public:
    bool Initialize(void* backendWindow, std::string& error) override;
    void NewFrame(const UiFrameInput& input) override;
    void Render() override;
    void Shutdown() override;
};

} // namespace eg::editor
