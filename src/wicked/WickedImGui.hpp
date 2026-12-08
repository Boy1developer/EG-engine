// Dear ImGui renderer backend for Wicked Engine.
// Adapted from Wicked's Samples/Example_ImGui_Docking (MIT). It draws ImGui through
// Wicked's graphics device, so panels work on whichever API Wicked picked (DX12/Vulkan).
#pragma once

#include "WickedEngine.h"

namespace eg::wicked {

// Call once after wi::Application::Initialize() and after ImGui::CreateContext().
bool ImGuiRendererInit();
void ImGuiRendererShutdown();
// Call from wi::Application::Compose(), after ImGui::Render().
void ImGuiRendererRender(wi::graphics::CommandList cmd);

}  // namespace eg::wicked
