#include <windows.h>

#include <imgui.h>

#include <eg/editor/EditorPanels.hpp>
#include <eg/render/DiligentRenderer.hpp>

#include <cstdint>
#include <cwchar>

namespace {

constexpr int kIconResourceId = 101;
eg::render::DiligentRenderer* g_renderer = nullptr;
eg::editor::EditorPanels* g_editor = nullptr;
bool g_cursorCaptured = false;

eg::render::DiligentBackend SelectRendererBackend(const wchar_t* commandLine)
{
    constexpr DWORD kBackendBufferCapacity = 32;
    wchar_t configuredBackend[kBackendBufferCapacity]{};
    const DWORD length = GetEnvironmentVariableW(L"EG_ENGINE_RENDERER_BACKEND",
                                                  configuredBackend,
                                                  kBackendBufferCapacity);
    eg::render::DiligentBackend backend = eg::render::DiligentBackend::Direct3D11;
    if (length > 0 && length < kBackendBufferCapacity &&
        _wcsicmp(configuredBackend, L"D3D12") == 0)
        backend = eg::render::DiligentBackend::Direct3D12;

    if (commandLine != nullptr && std::wcsstr(commandLine, L"--renderer=d3d11") != nullptr)
        backend = eg::render::DiligentBackend::Direct3D11;
    if (commandLine != nullptr && std::wcsstr(commandLine, L"--renderer=d3d12") != nullptr)
        backend = eg::render::DiligentBackend::Direct3D12;
    return backend;
}

LRESULT WINAPI WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INPUT && g_editor != nullptr) {
        UINT size = 0;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &size,
                            sizeof(RAWINPUTHEADER)) == 0 && size > 0) {
            alignas(RAWINPUT) BYTE buffer[sizeof(RAWINPUT) + sizeof(RAWMOUSE)]{};
            if (size <= sizeof(buffer) &&
                GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buffer, &size,
                                sizeof(RAWINPUTHEADER)) == size) {
                const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer);
                if (raw->header.dwType == RIM_TYPEMOUSE && g_cursorCaptured)
                    g_editor->AddRawMouseDelta(static_cast<float>(raw->data.mouse.lLastX),
                                               static_cast<float>(raw->data.mouse.lLastY));
            }
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    if (g_renderer != nullptr) {
        std::intptr_t result = 0;
        if (g_renderer->HandleWindowMessage(window, message, wParam, lParam, result))
            return static_cast<LRESULT>(result);
    }

    switch (message) {
    case WM_KILLFOCUS:
        if (g_cursorCaptured) {
            g_cursorCaptured = false;
            ClipCursor(nullptr);
            while (ShowCursor(TRUE) < 0) {}
        }
        break;
    case WM_SIZE:
        if (g_renderer != nullptr && wParam != SIZE_MINIMIZED) {
            const UINT width = static_cast<UINT>(LOWORD(lParam));
            const UINT height = static_cast<UINT>(HIWORD(lParam));
            if (width > 0 && height > 0)
                g_renderer->Resize(width, height);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0U) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void UpdateMouseCapture(HWND window, bool captureMouse)
{
    if (captureMouse == g_cursorCaptured)
        return;
    g_cursorCaptured = captureMouse;
    if (captureMouse) {
        RECT client{};
        GetClientRect(window, &client);
        POINT topLeft{client.left, client.top};
        POINT bottomRight{client.right, client.bottom};
        ClientToScreen(window, &topLeft);
        ClientToScreen(window, &bottomRight);
        const RECT clip{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
        ClipCursor(&clip);
        while (ShowCursor(FALSE) >= 0) {}
    } else {
        ClipCursor(nullptr);
        while (ShowCursor(TRUE) < 0) {}
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int showCommand)
{
    const wchar_t* className = L"EGEngineEditorWindow";
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_CLASSDC;
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(kIconResourceId));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = className;
    windowClass.hIconSm = windowClass.hIcon;
    if (RegisterClassExW(&windowClass) == 0)
        return 1;

    RECT windowRect{0, 0, 1440, 900};
    AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND window = CreateWindowExW(
        0, className, L"EG Engine", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        windowRect.right - windowRect.left, windowRect.bottom - windowRect.top,
        nullptr, nullptr, instance, nullptr);
    if (window == nullptr) {
        UnregisterClassW(className, instance);
        return 1;
    }

    RECT client{};
    GetClientRect(window, &client);
    eg::render::DiligentRenderer renderer(SelectRendererBackend(commandLine));
    g_renderer = &renderer;
    if (!renderer.Initialize(window, static_cast<std::uint32_t>(client.right - client.left),
                             static_cast<std::uint32_t>(client.bottom - client.top))) {
        MessageBoxW(window, L"Could not initialize the selected Diligent renderer backend.",
                    L"EG Engine", MB_ICONERROR);
        g_renderer = nullptr;
        renderer.Shutdown();
        DestroyWindow(window);
        UnregisterClassW(className, instance);
        return 1;
    }
    OutputDebugStringA(renderer.ActiveBackend());
    OutputDebugStringA(" initialized successfully.\n");

    ImGui::StyleColorsDark();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    RAWINPUTDEVICE rawMouse{};
    rawMouse.usUsagePage = 0x01;
    rawMouse.usUsage = 0x02;
    rawMouse.dwFlags = 0;
    rawMouse.hwndTarget = window;
    RegisterRawInputDevices(&rawMouse, 1, sizeof(rawMouse));

    ShowWindow(window, showCommand);
    UpdateWindow(window);

    eg::Scene scene;
    eg::editor::EditorPanels editor;
    eg::editor::SceneViewportRenderer viewport;
    g_editor = &editor;
    MSG message{};
    bool running = true;
    while (running) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!running)
            break;

        renderer.BeginFrame();
        renderer.BeginUiFrame();
        editor.Draw(scene, viewport, renderer);
        UpdateMouseCapture(window, editor.IsCameraCapturingMouse());
        renderer.EndFrame();
    }

    g_editor = nullptr;
    g_renderer = nullptr;
    if (g_cursorCaptured) {
        ClipCursor(nullptr);
        while (ShowCursor(TRUE) < 0) {}
        g_cursorCaptured = false;
    }
    renderer.Shutdown();
    DestroyWindow(window);
    UnregisterClassW(className, instance);
    return 0;
}
