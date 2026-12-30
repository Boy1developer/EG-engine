#include <eg/platform/IPlatform.hpp>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#else
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <GLFW/glfw3native.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace eg::platform {
namespace {

class GlfwPlatform final : public IPlatform {
public:
    ~GlfwPlatform() override { Shutdown(); }

    bool Initialize(const WindowDesc& desc, std::string& error) override
    {
        if (m_window != nullptr) {
            error = "the platform is already initialized";
            return false;
        }
        glfwSetErrorCallback(&GlfwPlatform::ErrorCallback);
        g_current = this;
        // Keep the first version on X11 (it also runs on XWayland); native
        // Wayland is a separate later step.
#ifndef _WIN32
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
        if (glfwInit() != GLFW_TRUE) {
            error = "glfwInit failed: " + m_lastError;
            return false;
        }
        m_initialized = true;
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, desc.visible ? GLFW_TRUE : GLFW_FALSE);
        glfwWindowHint(GLFW_RESIZABLE, desc.resizable ? GLFW_TRUE : GLFW_FALSE);
        m_window = glfwCreateWindow(static_cast<int>(desc.width),
                                   static_cast<int>(desc.height), desc.title.c_str(),
                                   nullptr, nullptr);
        if (m_window == nullptr) {
            error = "glfwCreateWindow failed: " + m_lastError;
            Shutdown();
            return false;
        }
        glfwSetKeyCallback(m_window, &GlfwPlatform::KeyCallback);
        glfwSetCharCallback(m_window, &GlfwPlatform::CharCallback);
        glfwSetMouseButtonCallback(m_window, &GlfwPlatform::MouseButtonCallback);
        glfwSetCursorPosCallback(m_window, &GlfwPlatform::CursorPosCallback);
        glfwSetScrollCallback(m_window, &GlfwPlatform::ScrollCallback);
        m_lastTime = glfwGetTime();
        Refresh();
        return true;
    }

    void Shutdown() override
    {
        if (m_window != nullptr) {
            glfwDestroyWindow(m_window);
            m_window = nullptr;
        }
        if (m_initialized) {
            glfwTerminate();
            m_initialized = false;
        }
        if (g_current == this)
            g_current = nullptr;
    }

    void PumpEvents() override
    {
        if (m_window == nullptr)
            return;
        m_pendingRawX = 0.0;
        m_pendingRawY = 0.0;
        m_pendingScrollX = 0.0;
        m_pendingScrollY = 0.0;
        m_events.keyEvents = 0;
        m_events.mouseButtonEvents = 0;
        m_events.charEvents = 0;
        glfwPollEvents();
        m_events.rawDeltaX = m_pendingRawX;
        m_events.rawDeltaY = m_pendingRawY;
        m_events.scrollX = m_pendingScrollX;
        m_events.scrollY = m_pendingScrollY;
        Refresh();
    }

    void WaitEvents(const double timeoutSeconds) override
    {
        if (m_window != nullptr)
            glfwWaitEventsTimeout(timeoutSeconds);
    }

    const PlatformEvents& Events() const override { return m_events; }

    bool ShouldClose() const override
    {
        return m_window == nullptr || glfwWindowShouldClose(m_window) == GLFW_TRUE;
    }

    void RequestClose() override
    {
        if (m_window != nullptr)
            glfwSetWindowShouldClose(m_window, GLFW_TRUE);
    }

    void CancelClose() override
    {
        if (m_window != nullptr)
            glfwSetWindowShouldClose(m_window, GLFW_FALSE);
    }

    void RestoreWindow() override
    {
        if (m_window != nullptr)
            glfwRestoreWindow(m_window);
    }

    void SetWindowSize(const std::uint32_t width, const std::uint32_t height) override
    {
        if (m_window != nullptr)
            glfwSetWindowSize(m_window, static_cast<int>(width), static_cast<int>(height));
    }

    void GetFramebufferSize(std::uint32_t& width, std::uint32_t& height) const override
    {
        width = m_events.framebufferWidth;
        height = m_events.framebufferHeight;
    }

    float ContentScale() const override { return m_events.contentScale; }

    NativeWindow Handle() const override
    {
        NativeWindow handle;
#ifdef _WIN32
        handle.type = NativeWindowType::Win32;
        handle.window = m_window == nullptr ? nullptr : glfwGetWin32Window(m_window);
#else
        handle.type = NativeWindowType::X11;
        handle.display = m_window == nullptr ? nullptr : glfwGetX11Display();
        handle.window = m_window == nullptr
            ? nullptr
            : reinterpret_cast<void*>(static_cast<std::uintptr_t>(
                  glfwGetX11Window(m_window)));
#endif
        return handle;
    }

    void* BackendWindow() const override { return m_window; }

    void SetCursorMode(const eg::CursorMode mode) override
    {
        m_cursorMode = mode;
        if (m_window == nullptr)
            return;
        switch (mode) {
        case eg::CursorMode::Locked:
            glfwSetInputMode(m_window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
            break;
        case eg::CursorMode::Hidden:
            glfwSetInputMode(m_window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
            break;
        default:
            glfwSetInputMode(m_window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
            break;
        }
    }

    eg::CursorMode GetCursorMode() const override { return m_cursorMode; }

    void SetRawMouseMotion(const bool enabled) override
    {
        m_rawMouseMotion = enabled;
        if (m_window == nullptr)
            return;
        if (enabled && glfwRawMouseMotionSupported() == GLFW_TRUE)
            glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
        else
            glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
    }

    void SetClipboardText(const std::string_view text) override
    {
        if (m_window != nullptr)
            glfwSetClipboardString(m_window, std::string(text).c_str());
    }

    std::string ClipboardText() const override
    {
        if (m_window == nullptr)
            return {};
        const char* text = glfwGetClipboardString(m_window);
        return text == nullptr ? std::string() : std::string(text);
    }

    void SetWindowTitle(const std::string_view title) override
    {
        if (m_window != nullptr)
            glfwSetWindowTitle(m_window, std::string(title).c_str());
    }

private:
    void Refresh()
    {
        if (m_window == nullptr)
            return;
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(m_window, &width, &height);
        m_events.framebufferWidth = width > 0 ? static_cast<std::uint32_t>(width) : 0;
        m_events.framebufferHeight = height > 0 ? static_cast<std::uint32_t>(height) : 0;
        float scaleX = 1.0F;
        float scaleY = 1.0F;
        glfwGetWindowContentScale(m_window, &scaleX, &scaleY);
        m_events.contentScale = scaleX > 0.0F ? scaleX : 1.0F;
        m_events.focused = glfwGetWindowAttrib(m_window, GLFW_FOCUSED) == GLFW_TRUE;
        m_events.minimized = glfwGetWindowAttrib(m_window, GLFW_ICONIFIED) == GLFW_TRUE;
        m_events.closeRequested = glfwWindowShouldClose(m_window) == GLFW_TRUE;
        const double now = glfwGetTime();
        m_events.deltaSeconds = now > m_lastTime ? now - m_lastTime : 0.0;
        m_lastTime = now;
        m_events.timeSeconds = now;
    }

    static void ErrorCallback(const int code, const char* description)
    {
        (void)code;
        if (g_current != nullptr)
            g_current->m_lastError = description == nullptr ? "" : description;
    }

    static void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods)
    {
        (void)window;
        (void)scancode;
        (void)mods;
        if (g_current == nullptr)
            return;
        ++g_current->m_events.keyEvents;
        g_current->m_events.lastKey = key;
        g_current->m_events.lastKeyAction = action;
    }

    static void CharCallback(GLFWwindow* window, unsigned int codepoint)
    {
        (void)window;
        (void)codepoint;
        if (g_current != nullptr)
            ++g_current->m_events.charEvents;
    }

    static void MouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
    {
        (void)window;
        (void)mods;
        if (g_current == nullptr)
            return;
        ++g_current->m_events.mouseButtonEvents;
        g_current->m_events.lastMouseButton = button;
        g_current->m_events.lastMouseButtonAction = action;
    }

    static void CursorPosCallback(GLFWwindow* window, double x, double y)
    {
        (void)window;
        if (g_current == nullptr)
            return;
        if (g_current->m_cursorMode == eg::CursorMode::Locked) {
            // While the cursor is disabled GLFW reports the motion delta.
            g_current->m_pendingRawX += x;
            g_current->m_pendingRawY += y;
        }
    }

    static void ScrollCallback(GLFWwindow* window, double x, double y)
    {
        (void)window;
        if (g_current == nullptr)
            return;
        g_current->m_pendingScrollX += x;
        g_current->m_pendingScrollY += y;
    }

    // One platform window per process is the supported model; the static
    // GLFW callbacks reach the instance through this.
    static inline GlfwPlatform* g_current = nullptr;

    GLFWwindow* m_window = nullptr;
    bool m_initialized = false;
    eg::CursorMode m_cursorMode = eg::CursorMode::Normal;
    bool m_rawMouseMotion = false;
    double m_lastTime = 0.0;
    double m_pendingRawX = 0.0;
    double m_pendingRawY = 0.0;
    double m_pendingScrollX = 0.0;
    double m_pendingScrollY = 0.0;
    std::string m_lastError;
    PlatformEvents m_events;
};

} // namespace

std::unique_ptr<IPlatform> CreatePlatform()
{
    return std::make_unique<GlfwPlatform>();
}

} // namespace eg::platform
