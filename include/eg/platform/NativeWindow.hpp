#pragma once

#include <cstdint>

namespace eg::platform {

// Which native window system produced the handles.
enum class NativeWindowType : std::uint8_t { Win32, X11, Wayland, Cocoa };

// The native handles the renderers consume (bgfx PlatformData, Diligent
// Win32). display is the X11 Display or the Wayland wl_display; it stays
// null on Win32.
struct NativeWindow {
    NativeWindowType type = NativeWindowType::Win32;
    void* display = nullptr;
    void* window = nullptr;
};

} // namespace eg::platform
