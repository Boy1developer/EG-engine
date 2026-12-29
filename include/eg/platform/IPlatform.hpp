#pragma once

#include <eg/engine/CursorLockPolicy.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace eg::platform {

// Which native window system produced the handles below.
enum class NativeWindowType : std::uint8_t { Win32, X11, Wayland, Cocoa };

// The native handles the renderers consume (Diligent Win32, Vulkan X11).
// display is the X11 Display; it stays null on Win32.
struct NativeWindow {
    NativeWindowType type = NativeWindowType::Win32;
    void* display = nullptr;
    void* window = nullptr;
};

struct WindowDesc {
    std::string title = "EG Engine";
    std::uint32_t width = 1440;
    std::uint32_t height = 900;
    bool visible = true;
    bool resizable = true;
};

// Input and window state collected since the previous PumpEvents. The ImGui
// backend is fed separately by imgui_impl_glfw; this is the subset the
// editor itself reads outside ImGui (raw mouse deltas while locked, sizing).
struct PlatformEvents {
    bool closeRequested = false;
    bool focused = false;
    bool minimized = false;
    std::uint32_t framebufferWidth = 0;
    std::uint32_t framebufferHeight = 0;
    float contentScale = 1.0F;
    double timeSeconds = 0.0;
    double deltaSeconds = 0.0;
    // Raw mouse motion deltas (pixels); non-zero only while raw motion is on.
    double rawDeltaX = 0.0;
    double rawDeltaY = 0.0;
    double scrollX = 0.0;
    double scrollY = 0.0;
    // Counters since the previous PumpEvents, for diagnostics and the
    // platform smoke test.
    std::uint32_t keyEvents = 0;
    std::uint32_t mouseButtonEvents = 0;
    std::uint32_t charEvents = 0;
    int lastKey = -1;
    int lastKeyAction = 0;
    int lastMouseButton = -1;
    int lastMouseButtonAction = 0;
};

// Window and input abstraction. Implementations own one native window and
// the OS event queue; they never create a graphics context (GLFW runs with
// GLFW_NO_API and the renderer attaches to NativeWindow).
class IPlatform {
public:
    virtual ~IPlatform() = default;

    virtual bool Initialize(const WindowDesc& desc, std::string& error) = 0;
    virtual void Shutdown() = 0;

    // Drains the OS event queue and refreshes Events().
    virtual void PumpEvents() = 0;
    virtual const PlatformEvents& Events() const = 0;
    // Blocks until an OS event arrives or the timeout (seconds) elapses.
    // Hosts wait here instead of busy-looping while minimized.
    virtual void WaitEvents(double timeoutSeconds) = 0;

    virtual bool ShouldClose() const = 0;
    virtual void RequestClose() = 0;
    // Clears a pending OS close request so the editor can ask about unsaved
    // changes first. No-ops by default; hosts that intercept the close
    // themselves (Win32 WM_CLOSE) never call this.
    virtual void CancelClose() {}
    // Un-minimizes the window so an unsaved-changes prompt is visible.
    virtual void RestoreWindow() {}

    // Resizes the native window (the swap chain follows through the host).
    virtual void SetWindowSize(std::uint32_t width, std::uint32_t height) = 0;

    virtual void GetFramebufferSize(std::uint32_t& width, std::uint32_t& height) const = 0;
    virtual float ContentScale() const = 0;
    virtual NativeWindow Handle() const = 0;
    // The windowing library's own window object (GLFWwindow* today), for its
    // backends (imgui_impl_glfw). Not a native OS handle - use Handle() for
    // the renderers.
    virtual void* BackendWindow() const = 0;

    // Cursor lock and raw mouse motion (see CursorLockPolicy).
    virtual void SetCursorMode(eg::CursorMode mode) = 0;
    virtual eg::CursorMode GetCursorMode() const = 0;
    virtual void SetRawMouseMotion(bool enabled) = 0;

    virtual void SetClipboardText(std::string_view text) = 0;
    virtual std::string ClipboardText() const = 0;
    virtual void SetWindowTitle(std::string_view title) = 0;
};

// Creates the platform for the current OS (GLFW today).
std::unique_ptr<IPlatform> CreatePlatform();

} // namespace eg::platform
