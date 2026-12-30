#include <windows.h>
#include <objbase.h>

#include <imgui.h>

#include <eg/editor/EditorApp.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/MouseCode.hpp>
#include <eg/render/DiligentRenderer.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <exception>
#include <vector>

namespace {

constexpr int kIconResourceId = 101;
eg::render::DiligentRenderer* g_renderer = nullptr;
// Cursor state shared with the window procedure (see ApplyCursorMode).
eg::CursorMode g_cursorMode = eg::CursorMode::Normal;
bool g_windowFocused = true;
bool g_windowMinimized = false;
bool g_closeRequested = false;
bool g_rawInputRegistered = false;
POINT g_lockPoint{};
std::int32_t g_rawDx = 0;
std::int32_t g_rawDy = 0;
// Per-frame debug counters (reset by the main loop after they are shown).
std::uint64_t g_rawEventsThisFrame = 0;
std::uint64_t g_rawBatchCalls = 0;
std::uint64_t g_win32CursorCalls = 0;

bool TrySelectRendererBackend(const wchar_t* commandLine,
                             eg::render::DiligentBackend& backend)
{
    if (commandLine != nullptr && std::wcsstr(commandLine, L"--renderer=d3d11") != nullptr) {
        backend = eg::render::DiligentBackend::Direct3D11;
        return true;
    }
    if (commandLine != nullptr && std::wcsstr(commandLine, L"--renderer=d3d12") != nullptr) {
        backend = eg::render::DiligentBackend::Direct3D12;
        return true;
    }

    constexpr DWORD kBackendBufferCapacity = 32;
    wchar_t configuredBackend[kBackendBufferCapacity]{};
    const DWORD length = GetEnvironmentVariableW(L"EG_ENGINE_RENDERER_BACKEND",
                                                  configuredBackend,
                                                  kBackendBufferCapacity);
    if (length == 0 || length >= kBackendBufferCapacity)
        return false;
    if (_wcsicmp(configuredBackend, L"D3D11") == 0) {
        backend = eg::render::DiligentBackend::Direct3D11;
        return true;
    }
    if (_wcsicmp(configuredBackend, L"D3D12") == 0) {
        backend = eg::render::DiligentBackend::Direct3D12;
        return true;
    }
    return false;
}

struct BackendPickerState {
    eg::render::DiligentBackend backend = eg::render::DiligentBackend::Direct3D11;
    bool accepted = false;
    bool done = false;
};

constexpr int kChooseD3D11 = 1001;
constexpr int kChooseD3D12 = 1002;

LRESULT CALLBACK BackendPickerProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<BackendPickerState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<BackendPickerState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }

    switch (message) {
    case WM_CREATE: {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        HWND label = CreateWindowExW(0, L"STATIC",
            L"Choose the graphics backend for this editor session:",
            WS_CHILD | WS_VISIBLE, 24, 22, 390, 28, window, nullptr, instance, nullptr);
        HWND d3d11 = CreateWindowExW(0, L"BUTTON", L"Direct3D 11 (Recommended)",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            24, 76, 185, 42, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kChooseD3D11)), instance, nullptr);
        HWND d3d12 = CreateWindowExW(0, L"BUTTON", L"Direct3D 12",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            224, 76, 185, 42, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kChooseD3D12)), instance, nullptr);
        const HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(d3d11, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(d3d12, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SetFocus(d3d11);
        return 0;
    }
    case WM_COMMAND:
        if (state != nullptr && (LOWORD(wParam) == kChooseD3D11 || LOWORD(wParam) == kChooseD3D12)) {
            state->backend = LOWORD(wParam) == kChooseD3D12
                ? eg::render::DiligentBackend::Direct3D12
                : eg::render::DiligentBackend::Direct3D11;
            state->accepted = true;
            state->done = true;
            DestroyWindow(window);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (state != nullptr) state->done = true;
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        if (state != nullptr) state->done = true;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool ChooseRendererBackend(const wchar_t* commandLine,
                           eg::render::DiligentBackend& backend)
{
    if (TrySelectRendererBackend(commandLine, backend))
        return true;

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const wchar_t className[] = L"EGEngineBackendPickerWindow";
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = BackendPickerProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    windowClass.lpszClassName = className;
    if (RegisterClassExW(&windowClass) == 0)
        return false;

    BackendPickerState state{};
    constexpr int width = 440;
    constexpr int height = 170;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    HWND picker = CreateWindowExW(WS_EX_DLGMODALFRAME, className,
        L"EG Engine - Choose Renderer", WS_CAPTION | WS_SYSMENU,
        x, y, width, height, nullptr, nullptr, instance, &state);
    if (picker != nullptr) {
        ShowWindow(picker, SW_SHOW);
        UpdateWindow(picker);
        MSG message{};
        while (!state.done && GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    UnregisterClassW(className, instance);
    if (!state.accepted)
        return false;
    backend = state.backend;
    return true;
}

// Next RAWINPUT structure in a GetRawInputBuffer batch: dwSize rounded up to
// the header alignment (the SDK macro is not portable across SDK versions).
RAWINPUT* NextRawInputBlock(RAWINPUT* input)
{
    const std::size_t aligned =
        (input->header.dwSize + sizeof(RAWINPUTHEADER) - 1) & ~(sizeof(RAWINPUTHEADER) - 1);
    return reinterpret_cast<RAWINPUT*>(reinterpret_cast<BYTE*>(input) + aligned);
}

void SetRawInputEnabled(const HWND window, const bool enabled)
{
    if (enabled == g_rawInputRegistered)
        return;
    RAWINPUTDEVICE device{};
    device.usUsagePage = 0x01;
    device.usUsage = 0x02;
    device.dwFlags = enabled ? 0U : RIDEV_REMOVE;
    device.hwndTarget = enabled ? window : nullptr;
    if (RegisterRawInputDevices(&device, 1, sizeof(device)))
        g_rawInputRegistered = enabled;
}

// Puts the one pixel clip back on the lock point (DPI or display change).
void ReclipCursor()
{
    if (g_cursorMode != eg::CursorMode::Locked)
        return;
    const RECT clip{g_lockPoint.x, g_lockPoint.y, g_lockPoint.x + 1, g_lockPoint.y + 1};
    ClipCursor(&clip);
}

// Applies a cursor mode. Win32 is only touched when the mode changes; the
// cursor is clipped to one pixel (so it cannot move and comes back exactly
// where it was) and hidden through WM_SETCURSOR while locked or hidden.
void ApplyCursorMode(const HWND window, const eg::CursorMode wanted)
{
    if (wanted == g_cursorMode)
        return; // steady state: no Win32 calls
    g_cursorMode = wanted;
    ++g_win32CursorCalls;
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGuiIO& io = ImGui::GetIO();
        if (wanted == eg::CursorMode::Normal)
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        else
            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    }
    switch (wanted) {
    case eg::CursorMode::Locked:
        SetRawInputEnabled(window, true);
        GetCursorPos(&g_lockPoint);
        ReclipCursor();
        break;
    case eg::CursorMode::Hidden:
        SetRawInputEnabled(window, false);
        ClipCursor(nullptr);
        break;
    default:
        SetRawInputEnabled(window, false);
        ClipCursor(nullptr);
        break;
    }
}

LRESULT WINAPI WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INPUT) {
        // The flag check comes first: in Normal/Hidden mode a WM_INPUT costs
        // no syscall (raw input is only registered while locked).
        if (g_cursorMode != eg::CursorMode::Locked)
            return DefWindowProcW(window, message, wParam, lParam);
        // Batched drain: a high polling-rate mouse sends many events per
        // frame. The stack buffer covers ordinary frames; when more events
        // are queued than it holds (slow frames at a high polling rate),
        // GetRawInputBuffer fails without consuming anything, so retry once
        // with a heap buffer sized to the request - dropping the batch
        // instead would freeze mouse look until the queue shrank again,
        // then apply the whole backlog as one jump.
        const auto drainEvents = [](RAWINPUT* input, const UINT count) {
            for (UINT index = 0; index < count; ++index) {
                ++g_rawEventsThisFrame;
                if (input->header.dwType == RIM_TYPEMOUSE) {
                    const RAWMOUSE& mouse = input->data.mouse;
                    // Absolute devices (Remote Desktop, VMs, tablets) report
                    // a position, not a delta: ignore them and fall back to
                    // the ImGui delta.
                    if ((mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                        g_rawDx += mouse.lLastX;
                        g_rawDy += mouse.lLastY;
                    }
                }
                input = NextRawInputBlock(input);
            }
        };
        alignas(RAWINPUT) BYTE buffer[16 * sizeof(RAWINPUT) + 8 * sizeof(RAWINPUTHEADER)]{};
        UINT size = sizeof(buffer);
        UINT count = GetRawInputBuffer(reinterpret_cast<PRAWINPUT>(buffer), &size,
                                            sizeof(RAWINPUTHEADER));
        if (count != static_cast<UINT>(-1)) {
            ++g_rawBatchCalls;
            drainEvents(reinterpret_cast<PRAWINPUT>(buffer), count);
        } else if (size > sizeof(buffer)) {
            std::vector<BYTE> heapBuffer(size);
            count = GetRawInputBuffer(reinterpret_cast<PRAWINPUT>(heapBuffer.data()), &size,
                                      sizeof(RAWINPUTHEADER));
            if (count != static_cast<UINT>(-1)) {
                ++g_rawBatchCalls;
                drainEvents(reinterpret_cast<PRAWINPUT>(heapBuffer.data()), count);
            }
        }
        DefWindowProcW(window, message, wParam, lParam);
        return 0;
    }

    if (g_renderer != nullptr) {
        std::intptr_t result = 0;
        if (g_renderer->HandleWindowMessage(window, message, wParam, lParam, result))
            return static_cast<LRESULT>(result);
    }

    switch (message) {
    case WM_SETCURSOR:
        // Cooperates with the ImGui backend: it leaves the cursor alone when
        // ImGuiConfigFlags_NoMouseCursorChange is set (our Locked/Hidden).
        if (LOWORD(lParam) == HTCLIENT &&
            (g_cursorMode == eg::CursorMode::Locked ||
             g_cursorMode == eg::CursorMode::Hidden)) {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_KILLFOCUS:
    case WM_CAPTURECHANGED:
    case WM_ENTERSIZEMOVE:
        if (message == WM_KILLFOCUS)
            g_windowFocused = false;
        ApplyCursorMode(window, eg::CursorMode::Normal);
        break;
    case WM_SETFOCUS:
        // No auto relock: the policy asks again on a later frame.
        g_windowFocused = true;
        break;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            g_windowFocused = false;
            ApplyCursorMode(window, eg::CursorMode::Normal);
        }
        break;
    case WM_SIZE: {
        g_windowMinimized = wParam == SIZE_MINIMIZED;
        if (g_windowMinimized)
            ApplyCursorMode(window, eg::CursorMode::Normal);
        if (g_renderer != nullptr && !g_windowMinimized) {
            const UINT width = static_cast<UINT>(LOWORD(lParam));
            const UINT height = static_cast<UINT>(HIWORD(lParam));
            if (width > 0 && height > 0)
                g_renderer->Resize(width, height);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        const UINT dpi = HIWORD(wParam);
        if (ImGui::GetCurrentContext() != nullptr)
            ImGui::GetIO().FontGlobalScale = static_cast<float>(dpi) / 96.0F;
        ReclipCursor();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (g_renderer != nullptr) {
            RECT client{};
            if (GetClientRect(window, &client) && client.right > client.left &&
                client.bottom > client.top)
                g_renderer->Resize(static_cast<UINT>(client.right),
                                   static_cast<UINT>(client.bottom));
        }
        ReclipCursor();
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0U) == SC_KEYMENU)
            return 0;
        break;
    case WM_CLOSE:
        // The editor decides through the unsaved-changes prompt; the loop
        // stops only once the close is approved.
        g_closeRequested = true;
        return 0;
    case WM_DESTROY:
        // Never rely on the OS to release the clip after a crash; the normal
        // path releases here and again at shutdown.
        ApplyCursorMode(window, eg::CursorMode::Normal);
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int showCommand)
{
    eg::editor::WriteStartupLog(L"Starting EG Engine.");
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        eg::editor::WriteStartupLog(L"Could not initialize the COM apartment required by file dialogs.");
        MessageBoxW(nullptr, L"Windows could not initialize file-dialog services.",
                    L"EG Engine", MB_ICONERROR | MB_OK);
        return 1;
    }
    struct ComApartmentGuard {
        ~ComApartmentGuard() { CoUninitialize(); }
    };
    [[maybe_unused]] const ComApartmentGuard comApartmentGuard{};
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    eg::render::DiligentBackend selectedBackend = eg::render::DiligentBackend::Direct3D11;
    eg::editor::WriteStartupLog(L"Opening the renderer picker.");
    if (!ChooseRendererBackend(commandLine, selectedBackend)) {
        eg::editor::WriteStartupLog(L"Renderer selection was cancelled or the picker could not open.");
        return 0;
    }
    eg::editor::WriteStartupLog(selectedBackend == eg::render::DiligentBackend::Direct3D11
        ? L"Selected Diligent Direct3D 11."
        : L"Selected Diligent Direct3D 12.");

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
    if (RegisterClassExW(&windowClass) == 0) {
        eg::editor::WriteStartupLog(L"Windows could not register the editor window class.");
        return 1;
    }

    RECT windowRect{0, 0, 1440, 900};
    AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND window = CreateWindowExW(
        0, className, L"EG Engine", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        windowRect.right - windowRect.left, windowRect.bottom - windowRect.top,
        nullptr, nullptr, instance, nullptr);
    if (window == nullptr) {
        eg::editor::WriteStartupLog(L"Windows could not create the editor window.");
        UnregisterClassW(className, instance);
        return 1;
    }
    eg::editor::WriteStartupLog(L"Editor window created.");

    RECT client{};
    GetClientRect(window, &client);
    eg::render::DiligentRenderer renderer(selectedBackend);
    g_renderer = &renderer;
    eg::editor::WriteStartupLog(L"Initializing the Diligent renderer.");
    if (!renderer.Initialize(window, static_cast<std::uint32_t>(client.right - client.left),
                             static_cast<std::uint32_t>(client.bottom - client.top))) {
        eg::editor::WriteStartupLog(renderer.InitializationError());
        MessageBoxW(window, renderer.InitializationError(),
                    L"EG Engine", MB_ICONERROR);
        g_renderer = nullptr;
        renderer.Shutdown();
        DestroyWindow(window);
        UnregisterClassW(className, instance);
        return 1;
    }
    OutputDebugStringA(renderer.ActiveBackend());
    OutputDebugStringA(" initialized successfully.\n");
    eg::editor::WriteStartupLog(L"Diligent renderer initialized successfully; starting the editor loop.");

    eg::editor::ApplyEditorTheme();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ShowWindow(window, showCommand);
    UpdateWindow(window);

    eg::editor::EditorApp app;
    MSG message{};
    bool running = true;
    try {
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
        if (g_closeRequested) {
            g_closeRequested = false;
            if (g_windowMinimized)
                ShowWindow(window, SW_RESTORE);
            app.RequestClose();
        }
        if (g_windowMinimized) {
            WaitMessage();
            continue;
        }

        // Raw input (only while the cursor is locked) becomes one float delta
        // per frame, clamped like the latch does.
        app.Panels().AddRawMouseDelta(
            (std::clamp)(static_cast<float>(g_rawDx), -eg::kMaxMouseDeltaPerFrame,
                         eg::kMaxMouseDeltaPerFrame),
            (std::clamp)(static_cast<float>(g_rawDy), -eg::kMaxMouseDeltaPerFrame,
                         eg::kMaxMouseDeltaPerFrame));
        g_rawDx = 0;
        g_rawDy = 0;
        app.Panels().SetMouseDebugCounters(g_rawEventsThisFrame, g_rawBatchCalls,
                                           g_win32CursorCalls);
        g_rawEventsThisFrame = 0;
        g_rawBatchCalls = 0;
        g_win32CursorCalls = 0;

        // File dialogs are modal; run queued actions between completed ImGui frames.
        // The cursor is released before a dialog so it is usable there.
        if (app.Panels().HasPendingFileDialog())
            ApplyCursorMode(window, eg::CursorMode::Normal);
        app.ProcessPendingActions(reinterpret_cast<std::uintptr_t>(window), renderer);
        app.DrawFrame(renderer, nullptr);
        ApplyCursorMode(window, g_windowFocused ? app.Panels().WantedCursorMode()
                                                : eg::CursorMode::Normal);
        app.EndFrame(renderer, nullptr);
        if (app.CloseApproved())
            running = false;
    }
    } catch (const std::exception& exception) {
        app.Panels().EmergencySave(app.Scene());
        std::wstring text = L"Unhandled exception: ";
        text += std::wstring(exception.what(),
                             exception.what() + std::strlen(exception.what()));
        eg::editor::WriteStartupLog(text.c_str());
        MessageBoxW(window, text.c_str(), L"EG Engine", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        app.Panels().EmergencySave(app.Scene());
        eg::editor::WriteStartupLog(L"Unhandled unknown exception in the editor loop.");
        MessageBoxW(window,
                    L"The editor hit an unexpected error. An emergency recovery file was "
                    L"written when possible.",
                    L"EG Engine", MB_OK | MB_ICONERROR);
        return 1;
    }

    g_renderer = nullptr;
    ApplyCursorMode(window, eg::CursorMode::Normal);
    renderer.Shutdown();
    DestroyWindow(window);
    UnregisterClassW(className, instance);
    return 0;
}
