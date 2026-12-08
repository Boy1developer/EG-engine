#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dxgi.h>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

#include <eg/editor/EditorPanels.hpp>
#include <eg/editor/EditorTheme.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam);

namespace {

constexpr int kIconResourceId = 101;

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swapChain = nullptr;
ID3D11RenderTargetView* g_renderTarget = nullptr;
bool g_imguiReady = false;
eg::editor::EditorPanels* g_editor = nullptr;
eg::Scene* g_scene = nullptr;
bool g_cursorCaptured = false;

std::optional<std::filesystem::path> ChooseSceneFile(HWND window, bool save)
{
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFilter = L"EG Engine scene (*.egscene)\0*.egscene\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(file[0]));
    dialog.lpstrDefExt = L"egscene";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL chosen = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
    if (!chosen)
        return std::nullopt;
    return std::filesystem::path(file);
}

eg::editor::UnsavedChoice ConfirmUnsaved(HWND window)
{
    switch (MessageBoxW(window, L"Save changes to the current scene?", L"EG Engine",
                        MB_YESNOCANCEL | MB_ICONWARNING)) {
    case IDYES: return eg::editor::UnsavedChoice::Save;
    case IDNO: return eg::editor::UnsavedChoice::Discard;
    default: return eg::editor::UnsavedChoice::Cancel;
    }
}

void ReleaseRenderTarget()
{
    if (g_renderTarget != nullptr) {
        g_renderTarget->Release();
        g_renderTarget = nullptr;
    }
}

bool CreateRenderTarget()
{
    ID3D11Texture2D* backBuffer = nullptr;
    const HRESULT getBufferResult = g_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(getBufferResult))
        return false;

    const HRESULT createViewResult = g_device->CreateRenderTargetView(backBuffer, nullptr, &g_renderTarget);
    backBuffer->Release();
    return SUCCEEDED(createViewResult);
}

bool CreateGraphicsDevice(HWND window)
{
    DXGI_SWAP_CHAIN_DESC swapChainDesc{};
    swapChainDesc.BufferCount = 2;
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferDesc.RefreshRate.Numerator = 60;
    swapChainDesc.BufferDesc.RefreshRate.Denominator = 1;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = window;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.Windowed = TRUE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    constexpr D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_0,
    };
    D3D_FEATURE_LEVEL selectedFeatureLevel{};
    const HRESULT result = D3D11CreateDeviceAndSwapChain(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        featureLevels,
        static_cast<UINT>(sizeof(featureLevels) / sizeof(featureLevels[0])),
        D3D11_SDK_VERSION,
        &swapChainDesc,
        &g_swapChain,
        &g_device,
        &selectedFeatureLevel,
        &g_context);
    if (FAILED(result))
        return false;

    (void)selectedFeatureLevel;
    return CreateRenderTarget();
}

void ReleaseGraphicsDevice()
{
    ReleaseRenderTarget();
    if (g_swapChain != nullptr) {
        g_swapChain->Release();
        g_swapChain = nullptr;
    }
    if (g_context != nullptr) {
        g_context->Release();
        g_context = nullptr;
    }
    if (g_device != nullptr) {
        g_device->Release();
        g_device = nullptr;
    }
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

    if (g_imguiReady && ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam))
        return 1;

    switch (message) {
    case WM_KILLFOCUS:
        if (g_cursorCaptured) {
            g_cursorCaptured = false;
            ClipCursor(nullptr);
            while (ShowCursor(TRUE) < 0) {}
        }
        break;
    case WM_SIZE:
        if (g_swapChain != nullptr && wParam != SIZE_MINIMIZED) {
            if (g_context != nullptr)
                g_context->OMSetRenderTargets(0, nullptr, nullptr);
            ReleaseRenderTarget();
            const UINT width = static_cast<UINT>(LOWORD(lParam));
            const UINT height = static_cast<UINT>(HIWORD(lParam));
            if (width > 0 && height > 0 &&
                SUCCEEDED(g_swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
                CreateRenderTarget();
            }
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0U) == SC_KEYMENU)
            return 0;
        break;
    case WM_CLOSE:
        if (g_editor != nullptr && g_scene != nullptr && !g_editor->ConfirmDiscard(*g_scene))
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

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    ImGui_ImplWin32_EnableDpiAwareness(); // Sharp text on scaled displays.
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
        0,
        className,
        L"EG Engine",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        windowRect.right - windowRect.left,
        windowRect.bottom - windowRect.top,
        nullptr,
        nullptr,
        instance,
        nullptr);
    if (window == nullptr) {
        UnregisterClassW(className, instance);
        return 1;
    }

    if (!CreateGraphicsDevice(window)) {
        MessageBoxW(window, L"Could not initialize the Direct3D 11 editor window.", L"EG Engine", MB_ICONERROR);
        ReleaseGraphicsDevice();
        DestroyWindow(window);
        UnregisterClassW(className, instance);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(window);
    eg::editor::ApplyEditorStyle(dpiScale);
    constexpr const char* uiFont = "C:\\Windows\\Fonts\\segoeui.ttf";
    if (GetFileAttributesA(uiFont) != INVALID_FILE_ATTRIBUTES) {
        ImGui::GetIO().Fonts->AddFontFromFileTTF(uiFont, 18.0F * dpiScale);
    } else {
        ImFontConfig fontConfig;
        fontConfig.SizePixels = 13.0F * dpiScale;
        ImGui::GetIO().Fonts->AddFontDefault(&fontConfig);
    }
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(g_device, g_context);
    RAWINPUTDEVICE rawMouse{};
    rawMouse.usUsagePage = 0x01;
    rawMouse.usUsage = 0x02;
    rawMouse.dwFlags = 0;
    rawMouse.hwndTarget = window;
    RegisterRawInputDevices(&rawMouse, 1, sizeof(rawMouse));
    eg::editor::SceneViewportRenderer viewport;
    if (!viewport.Initialize(g_device)) {
        MessageBoxW(window, L"Could not initialize the 3D scene viewport.", L"EG Engine", MB_ICONERROR);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        ReleaseGraphicsDevice();
        DestroyWindow(window);
        UnregisterClassW(className, instance);
        return 1;
    }
    g_imguiReady = true;

    (void)showCommand;
    ShowWindow(window, SW_SHOWMAXIMIZED); // Always fit the screen.
    UpdateWindow(window);

    eg::Scene scene;
    eg::editor::EditorPanels editor;
    g_editor = &editor;
    g_scene = &scene;
    editor.SetFileDialogs({
        [window] { return ChooseSceneFile(window, false); },
        [window] { return ChooseSceneFile(window, true); },
        [window] { return ConfirmUnsaved(window); },
    });
    editor.NewDefaultScene(scene);
    std::wstring title;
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

        editor.ProcessFileActions(scene);
        const std::wstring newTitle =
            (editor.ScenePath().empty() ? std::wstring(L"Untitled") : editor.ScenePath().filename().wstring()) +
            (editor.HasUnsavedChanges(scene) ? L"*" : L"") + L" - EG Engine";
        if (newTitle != title) {
            title = newTitle;
            SetWindowTextW(window, title.c_str());
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        editor.Draw(scene, viewport, g_context);
        const bool captureMouse = editor.IsCameraCapturingMouse();
        if (captureMouse != g_cursorCaptured) {
            g_cursorCaptured = captureMouse;
            if (captureMouse) {
                RECT client{};
                GetClientRect(window, &client);
                POINT topLeft{client.left, client.top};
                POINT bottomRight{client.right, client.bottom};
                ClientToScreen(window, &topLeft);
                ClientToScreen(window, &bottomRight);
                RECT clip{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
                ClipCursor(&clip);
                while (ShowCursor(FALSE) >= 0) {}
            } else {
                ClipCursor(nullptr);
                while (ShowCursor(TRUE) < 0) {}
            }
        }
        ImGui::Render();

        constexpr float clearColor[] = {0.075F, 0.085F, 0.11F, 1.0F};
        g_context->OMSetRenderTargets(1, &g_renderTarget, nullptr);
        g_context->ClearRenderTargetView(g_renderTarget, clearColor);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swapChain->Present(1, 0);
    }

    g_imguiReady = false;
    g_editor = nullptr;
    g_scene = nullptr;
    if (g_cursorCaptured) {
        ClipCursor(nullptr);
        while (ShowCursor(TRUE) < 0) {}
        g_cursorCaptured = false;
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    ReleaseGraphicsDevice();
    if (IsWindow(window))
        DestroyWindow(window);
    UnregisterClassW(className, instance);
    return 0;
}
