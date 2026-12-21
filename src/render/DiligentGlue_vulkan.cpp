// Vulkan (Linux) implementation of the Diligent renderer glue. This is the
// only renderer file that may include the X11 headers.
#include "DiligentPlatformGlue.hpp"

#include <eg/editor/StartupDiagnostics.hpp>

#include <EngineFactoryVk.h>
#include <GraphicsTypes.h>
#include <RenderDevice.h>
#include <SwapChain.h>
#include <RefCntAutoPtr.hpp>

#include <X11/Xlib.h>
#include <X11/Xlib-xcb.h>

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <system_error>

namespace eg::render::glue {
namespace {

// The X11 connection opened by the glue. IRenderer::Initialize carries only
// the native window id, so the glue owns the display connection; it is the
// same X server GLFW connected to. Closed by ShutdownPlatform.
Display* g_display = nullptr;

Display* EnsureDisplay()
{
    if (g_display == nullptr)
        g_display = XOpenDisplay(nullptr);
    return g_display;
}

} // namespace

bool CreateDeviceAndSwapChain(const DiligentBackend backend, void* nativeWindow,
                              const std::uint32_t width, const std::uint32_t height,
                              Diligent::RefCntAutoPtr<Diligent::IRenderDevice>& device,
                              Diligent::RefCntAutoPtr<Diligent::IDeviceContext>& context,
                              Diligent::RefCntAutoPtr<Diligent::ISwapChain>& swapChain,
                              const wchar_t*& error)
{
    using namespace Diligent;
    if (backend != DiligentBackend::Vulkan) {
        error = L"The Linux renderer only supports the Vulkan backend.";
        return false;
    }
    Display* display = EnsureDisplay();
    if (display == nullptr) {
        error = L"Linux could not open the X11 display (is DISPLAY set?).";
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: resolving the Vulkan device factory.");
    IEngineFactoryVk* factory = GetEngineFactoryVk();
    if (factory == nullptr) {
        error = L"The Diligent Vulkan factory is unavailable.";
        return false;
    }
    EngineVkCreateInfo engineInfo;
    // Validation in Debug builds and on demand; it needs the Khronos
    // validation layer at runtime.
    engineInfo.EnableValidation =
#ifdef NDEBUG
        std::getenv("EG_ENGINE_VK_VALIDATION") != nullptr;
#else
        true;
#endif
    IDeviceContext* immediateContext = nullptr;
    eg::editor::WriteStartupLog(L"Renderer: creating Vulkan device and context.");
    factory->CreateDeviceAndContextsVk(engineInfo, &device, &immediateContext);
    eg::editor::WriteStartupLog(L"Renderer: device/context call returned.");
    context.Attach(immediateContext);
    if (!device || !context) {
        error = L"Diligent could not create the Vulkan device or immediate context. Update the graphics driver and confirm Vulkan is installed.";
        return false;
    }

    SwapChainDesc swapChainDesc;
    eg::editor::WriteStartupLog(L"Renderer: creating the swap chain.");
    swapChainDesc.Width = width;
    swapChainDesc.Height = height;
    // Same intent as the Direct3D path: an sRGB back buffer with a depth
    // buffer, so both backends produce the same visual result.
    swapChainDesc.ColorBufferFormat = TEX_FORMAT_RGBA8_UNORM_SRGB;
    swapChainDesc.DepthBufferFormat = TEX_FORMAT_D32_FLOAT;
    LinuxNativeWindow linuxWindow;
    linuxWindow.WindowId = static_cast<Uint32>(reinterpret_cast<std::uintptr_t>(nativeWindow));
    linuxWindow.pDisplay = display;
    // Diligent prefers the XCB surface when a connection is provided and the
    // XCB surface extension is enabled (the usual Linux build).
    linuxWindow.pXCBConnection = XGetXCBConnection(display);
    factory->CreateSwapChainVk(device, context, swapChainDesc, linuxWindow, &swapChain);
    if (!swapChain) {
        error = L"Diligent could not attach a Vulkan swap chain to the editor window.";
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: swap chain created.");
    return true;
}

std::unique_ptr<Diligent::ImGuiImplDiligent> CreateImGui(Diligent::IRenderDevice* device,
                                                        const Diligent::SwapChainDesc& desc,
                                                        void*)
{
    return std::make_unique<Diligent::ImGuiImplDiligent>(
        Diligent::ImGuiDiligentCreateInfo{device, desc});
}

bool DeviceRemoved(const DiligentBackend, Diligent::IRenderDevice*)
{
    // This Diligent version exposes no device-lost query for Vulkan, and the
    // first Vulkan version does not recover from device loss anyway (D7):
    // report "not removed" so the Direct3D recovery path never runs here.
    return false;
}

bool ExecutableDirectory(std::filesystem::path& directory, const wchar_t*& error)
{
    std::error_code code;
    const std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", code);
    if (code || executable.empty()) {
        error = L"Linux could not locate the editor executable path.";
        return false;
    }
    directory = executable.parent_path();
    return true;
}

bool WindowClientSize(void* nativeWindow, std::uint32_t& width, std::uint32_t& height)
{
    if (g_display == nullptr || nativeWindow == nullptr)
        return false;
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(g_display,
                             static_cast<Window>(reinterpret_cast<std::uintptr_t>(nativeWindow)),
                             &attributes) == 0)
        return false;
    if (attributes.width <= 0 || attributes.height <= 0)
        return false;
    width = static_cast<std::uint32_t>(attributes.width);
    height = static_cast<std::uint32_t>(attributes.height);
    return true;
}

bool HandleNativeMessage(Diligent::ImGuiImplDiligent*, void*, std::uint32_t, std::uintptr_t,
                         std::intptr_t, std::intptr_t&)
{
    // GLFW owns the message loop on Linux; ImGui input comes from its backend.
    return false;
}

void LogDebugW(const wchar_t* message)
{
    std::fwprintf(stderr, L"%ls", message);
}

void LogDebugA(const char* message)
{
    std::fputs(message, stderr);
}

void ShutdownPlatform()
{
    if (g_display == nullptr)
        return;
    XCloseDisplay(g_display);
    g_display = nullptr;
}

} // namespace eg::render::glue
