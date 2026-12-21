// Vulkan smoke test: creates the platform window and brings up the Diligent
// Vulkan renderer through the same code the editor uses, presents a few
// cleared frames and shuts down. Runs under Xvfb with Mesa lavapipe in CI
// (no real GPU needed).
#include <eg/platform/IPlatform.hpp>
#include <eg/render/DiligentRenderer.hpp>

#include <imgui.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

int main()
{
    std::unique_ptr<eg::platform::IPlatform> platform = eg::platform::CreatePlatform();
    eg::platform::WindowDesc desc;
    desc.title = "EG Engine Vulkan test";
    desc.width = 640;
    desc.height = 360;
    desc.visible = false;
    std::string error;
    if (!platform->Initialize(desc, error)) {
        std::cerr << "FAIL: platform initialization - " << error << '\n';
        return EXIT_FAILURE;
    }

    const eg::platform::NativeWindow nativeWindow = platform->Handle();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);

    eg::render::DiligentRenderer renderer(eg::render::DiligentBackend::Vulkan);
    if (!renderer.Initialize(nativeWindow.window, width, height)) {
        std::wcerr << L"FAIL: renderer initialization - " << renderer.InitializationError()
                   << L'\n';
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    std::cout << renderer.ActiveBackend() << " initialized on a " << width << 'x' << height
              << " window\n";

    // Present a few cleared frames: BeginFrame/EndFrame around the ImGui
    // frame that the Diligent integration owns.
    for (int frame = 0; frame < 6; ++frame) {
        platform->PumpEvents();
        // No ImGui platform backend yet (imgui_impl_glfw arrives with the
        // editor UI step), so the display size is fed here; on Windows
        // imgui_impl_win32 does this.
        ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        renderer.BeginFrame();
        renderer.BeginUiFrame();
        renderer.EndFrame();
    }

    renderer.Shutdown();
    platform->Shutdown();
    std::cout << "Vulkan smoke test finished\n";
    return EXIT_SUCCESS;
}
