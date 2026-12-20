// Linux editor entry: GLFW window + ImGui platform backend + NullRenderer.
// Used by the CI smoke run today (--frames N exits after N frames) and the
// base for the bgfx renderer later.
#include <eg/editor/EditorApp.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/NullRenderer.hpp>

#include <imgui.h>
#include <imgui_impl_glfw.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

int main(const int argc, char** argv)
{
    int frames = 0;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--frames" && index + 1 < argc) {
            frames = std::atoi(argv[++index]);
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
    if (!ImGui_ImplGlfw_InitForOther(platform->Handle().window, true)) {
        std::fprintf(stderr, "editor: ImGui GLFW backend failed to initialize\n");
        ImGui::DestroyContext();
        platform->Shutdown();
        return 1;
    }

    eg::render::NullRenderer renderer;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);
    if (!renderer.Initialize(platform->Handle().window, width, height)) {
        std::fprintf(stderr, "editor: null renderer failed to initialize\n");
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        platform->Shutdown();
        return 1;
    }

    eg::editor::EditorRunOptions options;
    options.maxFrames = frames;
    const int exitCode = eg::editor::RunEditorLoop(
        *platform, renderer, options, [] { ImGui_ImplGlfw_NewFrame(); });

    renderer.Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    platform->Shutdown();
    return exitCode;
}
