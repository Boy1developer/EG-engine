// Linux editor entry: GLFW window + ImGui platform backend + a scene
// renderer. --renderer=bgfx-* selects the bgfx renderer; the null renderer is
// the default and stays the ImGui backend until D11 adds the bgfx one.
#include <eg/editor/EditorApp.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/BackendKind.hpp>
#include <eg/render/BgfxRenderer.hpp>
#include <eg/render/NullRenderer.hpp>

#include <imgui.h>
#include <imgui_impl_glfw.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

int main(const int argc, char** argv)
{
    int frames = 0;
    eg::render::BackendKind requested = eg::render::BackendKind::Null;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--frames" && index + 1 < argc) {
            frames = std::atoi(argv[++index]);
            continue;
        }
        constexpr std::string_view kRendererPrefix = "--renderer=";
        if (argument.rfind(kRendererPrefix, 0) == 0) {
            const std::optional<eg::render::BackendKind> kind =
                eg::render::ParseBackendKind(
                    argument.substr(kRendererPrefix.size()));
            if (!kind) {
                std::fprintf(stderr, "editor: unknown renderer '%.*s'\n",
                             static_cast<int>(argument.size()), argument.data());
                return 1;
            }
            requested = *kind;
            continue;
        }
        std::fprintf(stderr, "editor: unknown argument '%s'\n", argv[index]);
        return 1;
    }

    std::unique_ptr<eg::platform::IPlatform> platform = eg::platform::CreatePlatform();
    eg::platform::WindowDesc desc;
    desc.title = "EG Engine";
    // The scripted smoke run stays hidden; the interactive run shows.
    desc.visible = frames == 0;
    std::string error;
    if (!platform->Initialize(desc, error)) {
        std::fprintf(stderr, "editor: platform: %s\n", error.c_str());
        return 1;
    }
    std::fputs("editor: platform ready\n", stderr);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // No renderer backend: build the font atlas so ImGui::NewFrame accepts
    // the frames, and discard the texture data.
    unsigned char* pixels = nullptr;
    int fontWidth = 0;
    int fontHeight = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &fontWidth, &fontHeight);
    if (!ImGui_ImplGlfw_InitForOther(static_cast<GLFWwindow*>(platform->BackendWindow()),
                                    true)) {
        std::fprintf(stderr, "editor: ImGui GLFW backend failed to initialize\n");
        ImGui::DestroyContext();
        platform->Shutdown();
        return 1;
    }
    std::fputs("editor: imgui backend ready\n", stderr);

    eg::render::NullRenderer nullRenderer;
    std::unique_ptr<eg::render::BgfxRenderer> bgfxRenderer;
    if (eg::render::IsBgfxBackend(requested))
        bgfxRenderer = std::make_unique<eg::render::BgfxRenderer>(requested);
    eg::render::IRenderer& renderer =
        bgfxRenderer ? static_cast<eg::render::IRenderer&>(*bgfxRenderer) : nullRenderer;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);
    if (!renderer.Initialize(platform->Handle(), width, height)) {
        std::fprintf(stderr, "editor: renderer failed to initialize: %s\n",
                     renderer.InitializationError().c_str());
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        platform->Shutdown();
        return 1;
    }
    std::fprintf(stderr, "editor: renderer ready (%s)\n", renderer.ActiveBackend());

    eg::editor::EditorRunOptions options;
    options.maxFrames = frames;
    std::fputs("editor: entering the loop\n", stderr);
    const int exitCode = eg::editor::RunEditorLoop(
        *platform, renderer, nullRenderer, options, [] { ImGui_ImplGlfw_NewFrame(); });

    renderer.Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    platform->Shutdown();
    return exitCode;
}
