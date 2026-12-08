// Windows entry point for the Wicked-based EG Engine editor.
#include "EGApp.hpp"

#include <imgui.h>

#include <windows.h>

#include <filesystem>
#include <string>

namespace {
eg::wicked::EditorApp g_app;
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
    SetCurrentDirectoryW(std::filesystem::path(exePath).parent_path().c_str());

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Default to Vulkan: the DX12 backend fails creating its indirect draw command signatures
    // on this Intel UHD 620 driver (E_INVALIDARG). An explicit dx12 or vulkan argument wins.
    std::wstring arguments = commandLine != nullptr ? commandLine : L"";
    if (arguments.find(L"vulkan") == std::wstring::npos && arguments.find(L"dx12") == std::wstring::npos)
        arguments += L" vulkan";
    wi::arguments::Parse(arguments.c_str());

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
    if (!window)
        return 1;

    g_app.allow_hdr = false;  // Dear ImGui does not support HDR output.
    g_app.SetWindow(window);
    ShowWindow(window, showCommand);
    UpdateWindow(window);

    MSG message = {};
    while (message.message != WM_QUIT) {
        if (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessage(&message);
        } else {
            g_app.Run();
        }
    }
    return static_cast<int>(message.wParam);
}
