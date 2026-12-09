// Windows entry point for the Wicked-based EG Engine editor.
#include "EGApp.hpp"

#include <imgui.h>

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {
eg::wicked::EditorApp g_app;

std::filesystem::path g_boot_log_path;

// Small breadcrumb log next to the exe. A crash inside a graphics driver kills the process
// before anything can be reported, so each startup step is written to disk as it happens.
void BootLog(const char* message) {
    if (g_boot_log_path.empty())
        return;
    std::ofstream log(g_boot_log_path, std::ios::app);
    if (log)
        log << message << '\n';
}
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hWnd, message, wParam, lParam))
        return true;

    switch (message) {
    case WM_SIZE:
    case WM_DPICHANGED:
        if (g_app.is_window_active)
            g_app.SetWindow(hWnd);
        break;
    case WM_INPUT:
        wi::input::rawinput::ParseMessage(reinterpret_cast<void*>(lParam));
        break;
    case WM_KILLFOCUS:
        g_app.is_window_active = false;
        break;
    case WM_SETFOCUS:
        g_app.is_window_active = true;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

int APIENTRY wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR commandLine, _In_ int showCommand) {
    // Wicked and the ImGui shaders look for files relative to the working directory.
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const std::filesystem::path exeDirectory = std::filesystem::path(exePath).parent_path();
    SetCurrentDirectoryW(exeDirectory.c_str());

    g_boot_log_path = exeDirectory / L"eg_boot.log";
    {
        std::ofstream log(g_boot_log_path, std::ios::trunc);
        if (log)
            log << "EG Engine boot log\n";
    }
    BootLog("working directory set");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Default to DX12. The Intel UHD 620 Vulkan driver (igvk64.dll 31.0.101.2137) crashes with an
    // access violation inside the driver as soon as Wicked creates its Vulkan device, while the
    // DX12 backend runs on the same machine. The DX12 CreateCommandSignature warnings are
    // non-fatal and do not affect the regular indexed draws the renderer uses for meshes.
    // An explicit dx12 or vulkan argument still wins.
    std::wstring arguments = commandLine != nullptr ? commandLine : L"";
    const bool explicit_backend =
        arguments.find(L"vulkan") != std::wstring::npos || arguments.find(L"dx12") != std::wstring::npos;
    if (!explicit_backend)
        arguments += L" dx12";
    wi::arguments::Parse(arguments.c_str());
    BootLog(explicit_backend && arguments.find(L"vulkan") != std::wstring::npos ? "backend: vulkan"
                                                                               : "backend: dx12");

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WndProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.lpszClassName = L"EGEngineWickedWindow";
    RegisterClassExW(&windowClass);

    HWND window = CreateWindowW(windowClass.lpszClassName, L"EG Engine", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, 1600,
                                900, nullptr, nullptr, instance, nullptr);
    if (!window) {
        BootLog("window creation failed");
        return 1;
    }
    BootLog("window created");

    g_app.allow_hdr = false;  // Dear ImGui does not support HDR output.
    g_app.SetWindow(window);
    ShowWindow(window, showCommand);
    UpdateWindow(window);
    BootLog("entering main loop");

    MSG message = {};
    bool first_frame_done = false;
    while (message.message != WM_QUIT) {
        if (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessage(&message);
        } else {
            g_app.Run();
            if (!first_frame_done) {
                first_frame_done = true;
                BootLog("first frame submitted");
            }
        }
    }
    BootLog("main loop exited");
    return static_cast<int>(message.wParam);
}
