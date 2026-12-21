#pragma once

// Private glue between the portable Diligent renderer and the per-API
// platform code. One implementation file per backend:
//   DiligentGlue_d3d.cpp    - Direct3D 11/12 (Windows)
//   DiligentGlue_vulkan.cpp - Vulkan (Linux)
// DiligentRenderer.cpp must not include any graphics API header itself.

#include <eg/render/DiligentRenderer.hpp>

#include <DeviceContext.h>
#include <ImGuiImplDiligent.hpp>
#include <RefCntAutoPtr.hpp>
#include <RenderDevice.h>
#include <SwapChain.h>

#include <cstdint>
#include <filesystem>
#include <memory>

namespace eg::render::glue {

// Creates the Diligent device, immediate context and swap chain on the
// native window handle. On failure returns false, leaves the outputs empty
// and points error at a message for the startup log.
bool CreateDeviceAndSwapChain(DiligentBackend backend, void* nativeWindow,
                              std::uint32_t width, std::uint32_t height,
                              Diligent::RefCntAutoPtr<Diligent::IRenderDevice>& device,
                              Diligent::RefCntAutoPtr<Diligent::IDeviceContext>& context,
                              Diligent::RefCntAutoPtr<Diligent::ISwapChain>& swapChain,
                              const wchar_t*& error);

// Creates the Dear ImGui integration (platform and renderer backends) for the
// swap chain. Returns null on failure; exceptions propagate to the caller.
std::unique_ptr<Diligent::ImGuiImplDiligent> CreateImGui(Diligent::IRenderDevice* device,
                                                        const Diligent::SwapChainDesc& desc,
                                                        void* nativeWindow);

// True when the device was removed or lost and the renderer must recover.
bool DeviceRemoved(DiligentBackend backend, Diligent::IRenderDevice* device);

// Directory of the running executable; runtime assets live beside it.
// Returns false and points error at a platform message when it cannot be
// resolved.
bool ExecutableDirectory(std::filesystem::path& directory, const wchar_t*& error);

// Client area size of the native window (device-recovery path).
bool WindowClientSize(void* nativeWindow, std::uint32_t& width, std::uint32_t& height);

// Feeds a native window message to the ImGui platform backend when the
// backend owns the message loop (Win32). Returns true when it was consumed.
bool HandleNativeMessage(Diligent::ImGuiImplDiligent* imgui, void* nativeWindow,
                         std::uint32_t message, std::uintptr_t wParam,
                         std::intptr_t lParam, std::intptr_t& result);

// Debug output: the debugger on Windows, stderr elsewhere.
void LogDebugW(const wchar_t* message);
void LogDebugA(const char* message);

// Releases the platform resources the glue opened (the X11 connection on
// Linux; nothing on Windows). Called from the renderer shutdown after the
// device, context and swap chain are released.
void ShutdownPlatform();

} // namespace eg::render::glue
