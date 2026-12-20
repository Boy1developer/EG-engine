#pragma once

#include <eg/platform/NativeWindow.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>

namespace eg::render {

// The UI half of a backend: the editor draws its ImGui panels through this,
// separately from the scene renderer. Diligent implements it with
// ImGuiImplWin32 + ImGuiImplDiligent; bgfx will implement it with ImGuiBgfx.
class IUiBackend {
public:
    virtual ~IUiBackend() = default;

    // Starts the ImGui frame for the current window size.
    virtual void NewUiFrame(std::uint32_t width, std::uint32_t height) = 0;
    // Finalizes the ImGui frame (ImGui::Render) so the renderer's frame end
    // can submit the draw data.
    virtual void RenderUi() = 0;
    // ImTextureID (void* in this project) for a renderer texture handle.
    virtual void* TextureIdFor(TextureHandle texture) = 0;
    // Native window message routing for the platform backend (Win32 today).
    virtual bool HandleWindowMessage(const eg::platform::NativeWindow& window,
                                     std::uint32_t message, std::uintptr_t wParam,
                                     std::intptr_t lParam, std::intptr_t& result) = 0;
};

} // namespace eg::render
