// Linux editor host: a GLFW window plus the Diligent Vulkan renderer (the
// only graphics backend on Linux). --renderer=null runs without a GPU for CI,
// and --smoke-test runs a fixed number of frames and exits so CI can exercise
// the editor loop under Xvfb.
#include <eg/editor/EditorApp.hpp>
#include <eg/editor/GlfwUiBackend.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/NullUiBackend.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/BackendKind.hpp>
#include <eg/render/DiligentRenderer.hpp>
#include <eg/render/NullRenderer.hpp>

#include <imgui.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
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
    }    const eg::platform::NativeWindow nativeWindow = platform->Handle();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);

    std::unique_ptr<eg::render::IRenderer> renderer;
    std::unique_ptr<eg::editor::IUiBackend> uiBackend;
    if (options.backend == eg::render::BackendKind::Null) {
        renderer = std::make_unique<eg::render::NullRenderer>();
        if (!renderer->Initialize(nativeWindow.window, width, height)) {
            std::cerr << "The null renderer could not initialize.\n";
            platform->Shutdown();
            return 1;
        }
        // No ImGui integration exists in the null renderer, so the host owns
        // the ImGui context and a headless platform backend.
        ImGui::CreateContext();
        uiBackend = std::make_unique<eg::editor::NullUiBackend>();
        if (!uiBackend->Initialize(nullptr, error)) {
            std::cerr << "The UI backend could not initialize: " << error << '\n';
            renderer->Shutdown();
            platform->Shutdown();
            ImGui::DestroyContext();
            return 1;
        }
    } else {
        auto diligent = std::make_unique<eg::render::DiligentRenderer>(
            eg::render::DiligentBackend::Vulkan);
        if (!diligent->Initialize(nativeWindow.window, width, height)) {
            std::wcerr << L"The Vulkan renderer could not initialize: "
                       << diligent->InitializationError() << L'\n';
            std::cerr << "See the startup log at "
                      << eg::editor::StartupLogPath().string() << '\n';
            // The window exists, so a display is there for the error box.
            eg::editor::ShowErrorMessageBox(L"EG Engine", diligent->InitializationError());
            platform->Shutdown();
            return 1;
        }
        // The renderer owns the ImGui context and frame; GLFW only feeds input.
        uiBackend = std::make_unique<eg::editor::GlfwUiBackend>();
        if (!uiBackend->Initialize(platform->BackendWindow(), error)) {
            std::cerr << "The UI backend could not initialize: " << error << '\n';
            diligent->Shutdown();
            platform->Shutdown();
            return 1;
        }
        renderer = std::move(diligent);
    }

    if (options.smokeFrames > 0)
        ImGui::GetIO().IniFilename = nullptr; // no imgui.ini litter in CI
    eg::editor::ApplyEditorTheme();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    eg::editor::EditorApp app;
    if (options.smokeFrames > 0)
        app.Panels().SetSuppressRestorePrompt(true);
    bool running = true;
    int frames = 0;
    float contentScale = 0.0F;
    std::string windowTitle;
    try {
    while (running) {
        platform->PumpEvents();
        const eg::platform::PlatformEvents& events = platform->Events();
        if (platform->ShouldClose()) {
            // The editor asks about unsaved changes before closing.
            platform->CancelClose();
            if (events.minimized)
                platform->RestoreWindow();
            app.RequestClose();
        }
        if (events.minimized) {
            if (options.smokeFrames > 0) {
                if (++frames >= options.smokeFrames)
                    running = false;
            } else {
                // Block on the OS queue while minimized instead of spinning.
                platform->WaitEvents(0.1);
            }
            continue;
        }
        // HiDPI: the swap chain uses the framebuffer size and the UI font
        // follows the content scale.
        if (events.contentScale != contentScale) {
            contentScale = events.contentScale;
            ImGui::GetIO().FontGlobalScale = contentScale;
        }
        app.Panels().AddRawMouseDelta(static_cast<float>(events.rawDeltaX),
                                     static_cast<float>(events.rawDeltaY));
        // The swap chain follows the window size.
        if (events.framebufferWidth != width || events.framebufferHeight != height) {
            width = events.framebufferWidth;
            height = events.framebufferHeight;
            renderer->Resize(width, height);
        }
        if (app.Panels().HasPendingFileDialog())
            platform->SetCursorMode(eg::CursorMode::Normal);
        app.ProcessPendingActions(reinterpret_cast<std::uintptr_t>(nativeWindow.window),
                                  *renderer);
        app.DrawFrame(*renderer, uiBackend.get(),
                      {events.framebufferWidth, events.framebufferHeight,
                       static_cast<float>(events.deltaSeconds)});
        platform->SetCursorMode(events.focused ? app.Panels().WantedCursorMode()
                                               : eg::CursorMode::Normal);
        app.EndFrame(*renderer, uiBackend.get());
        // The panels compute the title (project name, build, dirty flag); the
        // host owns the window and applies it.
        if (!app.Panels().WindowTitle().empty() &&
            app.Panels().WindowTitle() != windowTitle) {
            windowTitle = app.Panels().WindowTitle();
            platform->SetWindowTitle(windowTitle);
        }
        if (options.smokeFrames > 0 && ++frames >= options.smokeFrames)
            running = false;
        if (app.CloseApproved())
            running = false;
    }
    } catch (const std::exception& exception) {
        app.Panels().EmergencySave(app.Scene());
        std::cerr << "Unhandled exception: " << exception.what() << '\n';
        const std::string text = std::string("The editor hit an unexpected error: ") +
                                 exception.what();
        eg::editor::ShowErrorMessageBox(L"EG Engine", std::wstring(text.begin(), text.end()));
        return 1;
    } catch (...) {
        app.Panels().EmergencySave(app.Scene());
        std::cerr << "Unhandled unknown exception in the editor loop.\n";
        eg::editor::ShowErrorMessageBox(
            L"EG Engine",
            L"The editor hit an unexpected error. An emergency recovery file was written "
            L"when possible.");
        return 1;
    }

    uiBackend->Shutdown();
    renderer->Shutdown();
    platform->Shutdown();
    if (options.backend == eg::render::BackendKind::Null)
        ImGui::DestroyContext();
    return 0;
}
