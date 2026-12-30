// Smoke test for the platform layer: creates a real native window (hidden
// unless --visible), pumps events for about a second, and checks sizing,
// clipboard, title and cursor modes. Runs under xvfb-run on Linux CI.
#include <eg/platform/IPlatform.hpp>
#include <eg/render/BackendKind.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {

void Check(const bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

const char* TypeName(const eg::platform::NativeWindowType type)
{
    switch (type) {
    case eg::platform::NativeWindowType::Win32: return "Win32";
    case eg::platform::NativeWindowType::X11: return "X11";
    case eg::platform::NativeWindowType::Wayland: return "Wayland";
    case eg::platform::NativeWindowType::Cocoa: return "Cocoa";
    }
    return "unknown";
}

} // namespace

int main(const int argc, char** argv)
{
    bool visible = false;
    for (int index = 1; index < argc; ++index) {
        if (std::string(argv[index]) == "--visible")
            visible = true;
    }

    std::unique_ptr<eg::platform::IPlatform> platform = eg::platform::CreatePlatform();
    eg::platform::WindowDesc desc;
    desc.title = "EG Engine platform test";
    desc.width = 640;
    desc.height = 360;
    desc.visible = visible;
    std::string error;
    Check(platform->Initialize(desc, error), "platform initializes - " + error);

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);
    Check(width > 0 && height > 0, "framebuffer has a size");

    const eg::platform::NativeWindow handle = platform->Handle();
    Check(handle.window != nullptr, "native window handle exists");
#ifdef _WIN32
    Check(handle.type == eg::platform::NativeWindowType::Win32, "native type is Win32");
#else
    Check(handle.type == eg::platform::NativeWindowType::X11, "native type is X11");
    Check(handle.display != nullptr, "X11 display exists");
#endif
    Check(platform->BackendWindow() != nullptr, "backend window exists");

    platform->SetWindowTitle("EG Engine platform test - title");
    platform->SetClipboardText("EG Engine platform clipboard");
    Check(platform->ClipboardText() == "EG Engine platform clipboard",
          "clipboard round trip");

    // Waiting for events must return (after at most the timeout), not hang.
    const auto waitStart = std::chrono::steady_clock::now();
    platform->WaitEvents(0.01);
    Check(std::chrono::steady_clock::now() - waitStart < std::chrono::seconds(5),
          "WaitEvents returns promptly");

    platform->SetCursorMode(eg::CursorMode::Hidden);
    Check(platform->GetCursorMode() == eg::CursorMode::Hidden, "hidden cursor mode");
    platform->SetCursorMode(eg::CursorMode::Locked);
    platform->SetRawMouseMotion(true);
    Check(platform->GetCursorMode() == eg::CursorMode::Locked, "locked cursor mode");
    platform->SetRawMouseMotion(false);
    platform->SetCursorMode(eg::CursorMode::Normal);
    Check(platform->GetCursorMode() == eg::CursorMode::Normal, "normal cursor mode");

    // Pump for about a second so real mouse/keyboard events (when a person
    // runs it) are reported; CI has no input, so the counters may stay zero.
    std::uint32_t keyEvents = 0;
    std::uint32_t mouseEvents = 0;
    std::uint32_t charEvents = 0;
    for (int frame = 0; frame < 60; ++frame) {
        platform->PumpEvents();
        const eg::platform::PlatformEvents& events = platform->Events();
        keyEvents += events.keyEvents;
        mouseEvents += events.mouseButtonEvents;
        charEvents += events.charEvents;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    std::cout << "platform " << TypeName(handle.type) << " window " << width << 'x' << height
              << ", content scale " << platform->ContentScale()
              << ", events: keys " << keyEvents << ", mouse " << mouseEvents
              << ", chars " << charEvents << '\n';

    platform->RequestClose();
    Check(platform->ShouldClose(), "close request is reported");

    // Backend availability is per platform: Direct3D on Windows, Vulkan on Linux.
#ifdef _WIN32
    Check(eg::render::BackendKindAvailable(eg::render::BackendKind::DiligentD3D11),
          "Direct3D 11 is available on Windows");
    Check(!eg::render::BackendKindAvailable(eg::render::BackendKind::DiligentVulkan),
          "Vulkan is not available on Windows");
    Check(eg::render::DefaultBackendKind() == eg::render::BackendKind::DiligentD3D11,
          "Windows defaults to Direct3D 11");
#else
    Check(eg::render::BackendKindAvailable(eg::render::BackendKind::DiligentVulkan),
          "Vulkan is available on Linux");
    Check(!eg::render::BackendKindAvailable(eg::render::BackendKind::DiligentD3D11),
          "Direct3D 11 is not available on Linux");
    Check(eg::render::DefaultBackendKind() == eg::render::BackendKind::DiligentVulkan,
          "Linux defaults to Vulkan");
#endif
    Check(eg::render::BackendKindAvailable(eg::render::BackendKind::Null),
          "the null backend is available everywhere");
    Check(eg::render::ParseBackendKind("Vulkan") == eg::render::BackendKind::DiligentVulkan,
          "backend names parse case-insensitively");
    Check(!eg::render::ParseBackendKind("opengl").has_value(),
          "unknown backend names are rejected");

    platform->Shutdown();
    std::cout << "Platform test finished\n";
    return EXIT_SUCCESS;
}
