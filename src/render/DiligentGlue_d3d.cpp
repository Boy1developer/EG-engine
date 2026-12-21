// Direct3D 11/12 implementation of the Diligent renderer glue. This is the
// only renderer file that may include the Windows graphics headers.
#include "DiligentPlatformGlue.hpp"

#include <eg/editor/StartupDiagnostics.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef LoadImage
#undef LoadImage // Win32's resource-loading macro conflicts with eg::LoadImage.
#endif
#include <d3d11.h>
#include <d3d12.h>

#include <EngineFactoryD3D11.h>
#include <EngineFactoryD3D12.h>
#include <RenderDeviceD3D11.h>
#include <RenderDeviceD3D12.h>
#include <Win32NativeWindow.h>
#include <ImGuiImplWin32.hpp>

#include <string>

namespace eg::render::glue {
namespace {

// The Win32 ImGui backend owns the window message hook; the portable renderer
// only holds the ImGuiImplDiligent base. One editor window per process, so a
// file-local pointer is enough to reach the Win32_ProcHandler.
Diligent::ImGuiImplWin32* g_win32ImGui = nullptr;

} // namespace

bool CreateDeviceAndSwapChain(const DiligentBackend backend, void* nativeWindow,
                              const std::uint32_t width, const std::uint32_t height,
                              Diligent::RefCntAutoPtr<Diligent::IRenderDevice>& device,
                              Diligent::RefCntAutoPtr<Diligent::IDeviceContext>& context,
                              Diligent::RefCntAutoPtr<Diligent::ISwapChain>& swapChain,
                              const wchar_t*& error)
{
    using namespace Diligent;
    const HWND window = static_cast<HWND>(nativeWindow);
    IDeviceContext* immediateContext = nullptr;
    if (backend == DiligentBackend::Direct3D12) {
        eg::editor::WriteStartupLog(L"Renderer: resolving D3D12 device factory.");
        IEngineFactoryD3D12* factory = GetEngineFactoryD3D12();
        if (factory == nullptr) {
            error = L"The Diligent Direct3D 12 factory is unavailable.";
            return false;
        }
        EngineD3D12CreateInfo engineInfo;
        eg::editor::WriteStartupLog(L"Renderer: creating D3D12 device and context.");
        factory->CreateDeviceAndContextsD3D12(engineInfo, &device, &immediateContext);
    } else {
        eg::editor::WriteStartupLog(L"Renderer: resolving D3D11 device factory.");
        IEngineFactoryD3D11* factory = GetEngineFactoryD3D11();
        if (factory == nullptr) {
            error = L"The Diligent Direct3D 11 factory is unavailable.";
            return false;
        }
        EngineD3D11CreateInfo engineInfo;
        engineInfo.GraphicsAPIVersion = {11, 0};
        eg::editor::WriteStartupLog(L"Renderer: creating D3D11 device and context.");
        factory->CreateDeviceAndContextsD3D11(engineInfo, &device, &immediateContext);
    }
    eg::editor::WriteStartupLog(L"Renderer: device/context call returned.");
    context.Attach(immediateContext);
    if (!device || !context) {
        error = L"Diligent could not create the Direct3D device or immediate context. Update the graphics driver and confirm Direct3D 11 is available.";
        return false;
    }

    SwapChainDesc swapChainDesc;
    eg::editor::WriteStartupLog(L"Renderer: creating the swap chain.");
    swapChainDesc.Width = width;
    swapChainDesc.Height = height;
    swapChainDesc.ColorBufferFormat = TEX_FORMAT_RGBA8_UNORM_SRGB;
    swapChainDesc.DepthBufferFormat = TEX_FORMAT_D32_FLOAT;
    Win32NativeWindow windowHandle{window};
    if (backend == DiligentBackend::Direct3D12) {
        GetEngineFactoryD3D12()->CreateSwapChainD3D12(device, context, swapChainDesc,
                                                      FullScreenModeDesc{}, windowHandle,
                                                      &swapChain);
    } else {
        GetEngineFactoryD3D11()->CreateSwapChainD3D11(device, context, swapChainDesc,
                                                      FullScreenModeDesc{}, windowHandle,
                                                      &swapChain);
    }
    if (!swapChain) {
        error = L"Diligent could not attach a Direct3D swap chain to the editor window.";
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: swap chain created.");
    return true;
}

std::unique_ptr<Diligent::ImGuiImplDiligent> CreateImGui(Diligent::IRenderDevice* device,
                                                        const Diligent::SwapChainDesc& desc,
                                                        void* nativeWindow)
{
    std::unique_ptr<Diligent::ImGuiImplWin32> imgui = Diligent::ImGuiImplWin32::Create(
        Diligent::ImGuiDiligentCreateInfo{device, desc}, static_cast<HWND>(nativeWindow));
    g_win32ImGui = imgui.get();
    return imgui;
}

bool DeviceRemoved(const DiligentBackend backend, Diligent::IRenderDevice* device)
{
    using namespace Diligent;
    if (device == nullptr)
        return true;
    if (backend == DiligentBackend::Direct3D12) {
        IRenderDeviceD3D12* nativeDevice = nullptr;
        device->QueryInterface(IID_RenderDeviceD3D12,
                               reinterpret_cast<IObject**>(&nativeDevice));
        if (nativeDevice == nullptr)
            return true;
        const HRESULT reason = nativeDevice->GetD3D12Device()->GetDeviceRemovedReason();
        nativeDevice->Release();
        return FAILED(reason);
    }
    IRenderDeviceD3D11* nativeDevice = nullptr;
    device->QueryInterface(IID_RenderDeviceD3D11,
                           reinterpret_cast<IObject**>(&nativeDevice));
    if (nativeDevice == nullptr)
        return true;
    const HRESULT reason = nativeDevice->GetD3D11Device()->GetDeviceRemovedReason();
    nativeDevice->Release();
    return FAILED(reason);
}

bool ExecutableDirectory(std::filesystem::path& directory, const wchar_t*& error)
{
    std::wstring executablePath(32768, L'\0');
    const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath.data(),
                                                static_cast<DWORD>(executablePath.size()));
    if (pathLength == 0 || pathLength >= executablePath.size()) {
        error = L"Windows could not locate the editor executable path.";
        return false;
    }
    executablePath.resize(pathLength);
    directory = std::filesystem::path(executablePath).parent_path();
    return true;
}

bool WindowClientSize(void* nativeWindow, std::uint32_t& width, std::uint32_t& height)
{
    RECT client{};
    if (!GetClientRect(static_cast<HWND>(nativeWindow), &client) ||
        client.right <= client.left || client.bottom <= client.top)
        return false;
    width = static_cast<std::uint32_t>(client.right - client.left);
    height = static_cast<std::uint32_t>(client.bottom - client.top);
    return true;
}

bool HandleNativeMessage(Diligent::ImGuiImplDiligent* imgui, void* nativeWindow,
                         const std::uint32_t message, const std::uintptr_t wParam,
                         const std::intptr_t lParam, std::intptr_t& result)
{
    // The base pointer is the liveness check: after Shutdown it is null while
    // the file-local Win32 pointer may still refer to the destroyed object.
    if (imgui == nullptr || g_win32ImGui == nullptr || nativeWindow == nullptr)
        return false;
    const LRESULT handled = g_win32ImGui->Win32_ProcHandler(
        static_cast<HWND>(nativeWindow), message, static_cast<WPARAM>(wParam),
        static_cast<LPARAM>(lParam));
    if (handled == 0)
        return false;
    result = static_cast<std::intptr_t>(handled);
    return true;
}

void LogDebugW(const wchar_t* message)
{
    OutputDebugStringW(message);
}

void LogDebugA(const char* message)
{
    OutputDebugStringA(message);
}

void ShutdownPlatform()
{
    // Nothing to release: the Win32 window is owned by the editor host.
}

} // namespace eg::render::glue
