// Linux editor host: a GLFW window plus the Diligent Vulkan renderer (the
// only graphics backend on Linux). --renderer=null runs without a GPU for CI,
// and --smoke-test runs a fixed number of frames and exits so CI can exercise
// the editor loop under Xvfb.
#include <eg/editor/EditorApp.hpp>
#include <eg/editor/NullUiBackend.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/BackendKind.hpp>
#include <eg/render/NullRenderer.hpp>

#include <imgui.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

struct Options {
    eg::render::BackendKind backend = eg::render::DefaultBackendKind();
    // > 0: run that many frames and exit (CI); 0: run until the window closes.
    int smokeFrames = 0;
};

enum class ParseResult { Run, ExitOk, ExitError };

bool StartsWith(const std::string_view text, const std::string_view prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

void PrintUsage()
{
    std::cout << "EG Engine editor (Linux)\n"
                 "  --renderer=<backend>  vulkan (default) or null\n"
                 "  --smoke-test[=N]      run N frames (default 60) and exit\n";
}

ParseResult ParseOptions(const int argc, char** argv, Options& options)
{
    if (const char* configured = std::getenv("EG_ENGINE_RENDERER_BACKEND");
        configured != nullptr && *configured != '\0') {
        if (const std::optional<eg::render::BackendKind> backend =
                eg::render::ParseBackendKind(configured)) {
            options.backend = *backend;
        } else {
            std::cerr << "Ignoring unknown EG_ENGINE_RENDERER_BACKEND '" << configured << "'.\n";
        }
    }
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (argument == "--help" || argument == "-h") {
            PrintUsage();
            return ParseResult::ExitOk;
        }
        if (StartsWith(argument, "--renderer=")) {
            const std::string_view name = argument.substr(std::strlen("--renderer="));
            const std::optional<eg::render::BackendKind> backend =
                eg::render::ParseBackendKind(name);
            if (!backend.has_value()) {
                std::cerr << "Unknown renderer '" << name
                          << "'. Use --renderer=vulkan or --renderer=null.\n";
                return ParseResult::ExitError;
            }
            options.backend = *backend;
            continue;
        }
        if (argument == "--smoke-test") {
            options.smokeFrames = 60;
            continue;
        }
        if (StartsWith(argument, "--smoke-test=")) {
            const std::string count(argument.substr(std::strlen("--smoke-test=")));
            options.smokeFrames = std::atoi(count.c_str());
            if (options.smokeFrames <= 0) {
                std::cerr << "--smoke-test needs a positive frame count.\n";
                return ParseResult::ExitError;
            }
            continue;
        }
        std::cerr << "Unknown argument '" << argument << "'.\n";
        return ParseResult::ExitError;
    }
    return ParseResult::Run;
}

} // namespace

int main(const int argc, char** argv)
{
    Options options;
    switch (ParseOptions(argc, argv, options)) {
    case ParseResult::ExitOk: return 0;
    case ParseResult::ExitError: return 1;
    case ParseResult::Run: break;
    }

    if (!eg::render::BackendKindAvailable(options.backend)) {
        std::cerr << eg::render::BackendKindName(options.backend)
                  << " is not available on Linux.\n";
        return 1;
    }

    std::unique_ptr<eg::platform::IPlatform> platform = eg::platform::CreatePlatform();
    eg::platform::WindowDesc windowDesc;
    windowDesc.title = "EG Engine";
    windowDesc.width = 1440;
    windowDesc.height = 900;
    std::string error;
    if (!platform->Initialize(windowDesc, error)) {
        std::cerr << "Could not create the editor window: " << error << '\n';
        return 1;
    }

    std::unique_ptr<eg::render::IRenderer> renderer;
    if (options.backend == eg::render::BackendKind::Null) {
        renderer = std::make_unique<eg::render::NullRenderer>();
    } else {
        // The Diligent Vulkan device and swap chain are wired in the next
        // steps of the Linux port; the backend exists but has no renderer yet.
        std::cerr << "The Vulkan renderer is not wired yet on Linux; run with "
                     "--renderer=null meanwhile.\n";
        platform->Shutdown();
        return 1;
    }
    const eg::platform::NativeWindow nativeWindow = platform->Handle();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);
    if (!renderer->Initialize(nativeWindow.window, width, height)) {
        std::cerr << "The renderer could not initialize.\n";
        platform->Shutdown();
        return 1;
    }

    ImGui::CreateContext();
    if (options.smokeFrames > 0)
        ImGui::GetIO().IniFilename = nullptr; // no imgui.ini litter in CI
    eg::editor::ApplyEditorTheme();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    eg::editor::NullUiBackend uiBackend;
    if (!uiBackend.Initialize(platform->BackendWindow(), error)) {
        std::cerr << "The UI backend could not initialize: " << error << '\n';
        renderer->Shutdown();
        platform->Shutdown();
        ImGui::DestroyContext();
        return 1;
    }

    eg::editor::EditorApp app;
    bool running = true;
    int frames = 0;
    while (running && !platform->ShouldClose()) {
        platform->PumpEvents();
        const eg::platform::PlatformEvents& events = platform->Events();
        if (events.minimized) {
            if (options.smokeFrames > 0 && ++frames >= options.smokeFrames)
                running = false;
            continue;
        }
        app.Panels().AddRawMouseDelta(static_cast<float>(events.rawDeltaX),
                                     static_cast<float>(events.rawDeltaY));
        if (app.Panels().HasPendingFileDialog())
            platform->SetCursorMode(eg::CursorMode::Normal);
        app.ProcessPendingActions(reinterpret_cast<std::uintptr_t>(nativeWindow.window),
                                  *renderer);
        app.DrawFrame(*renderer, &uiBackend,
                      {events.framebufferWidth, events.framebufferHeight,
                       static_cast<float>(events.deltaSeconds)});
        platform->SetCursorMode(events.focused ? app.Panels().WantedCursorMode()
                                               : eg::CursorMode::Normal);
        app.EndFrame(*renderer, &uiBackend);
        if (options.smokeFrames > 0 && ++frames >= options.smokeFrames)
            running = false;
    }

    uiBackend.Shutdown();
    renderer->Shutdown();
    platform->Shutdown();
    ImGui::DestroyContext();
    return 0;
}
