#include <eg/editor/NullUiBackend.hpp>

#include <imgui.h>

namespace eg::editor {

bool NullUiBackend::Initialize(void*, std::string&)
{
    return true;
}

void NullUiBackend::NewFrame(const UiFrameInput& input)
{
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(input.width), static_cast<float>(input.height));
    io.DeltaTime = input.deltaSeconds > 0.0F ? input.deltaSeconds : 1.0F / 60.0F;
    ImGui::NewFrame();
}

void NullUiBackend::Render()
{
    ImGui::Render();
}

void NullUiBackend::Shutdown() {}

} // namespace eg::editor
