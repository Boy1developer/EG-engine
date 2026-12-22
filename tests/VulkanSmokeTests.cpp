// Vulkan smoke test: creates the platform window and brings up the Diligent
// Vulkan renderer through the same code the editor uses, renders a small
// scene (geometry, PBR materials, directional shadows) for a few frames,
// presents and shuts down. Runs under Xvfb with Mesa lavapipe in CI (no real
// GPU needed); a visual check on real hardware is the owner's.
#include <eg/editor/EditorCamera.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/DiligentRenderer.hpp>
#include <eg/engine/Scene.hpp>

#include <imgui.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace {

// Scene content switches, so one CI run can bisect a Debug-only trap:
// --mode=empty|geometry|lights|shadows|full (default full).
struct SceneMode {
    bool geometry = true;
    bool hemisphereLight = true;
    bool directionalLight = true;
};

SceneMode ParseMode(const int argc, char** argv)
{
    SceneMode mode;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        constexpr std::string_view prefix = "--mode=";
        if (argument.substr(0, prefix.size()) != prefix)
            continue;
        const std::string_view name = argument.substr(prefix.size());
        mode = {};
        if (name == "geometry") {
            mode.geometry = true;
        } else if (name == "lights") {
            mode.geometry = true;
            mode.hemisphereLight = true;
        } else if (name == "shadows") {
            mode.geometry = true;
            mode.directionalLight = true;
        } else if (name == "full") {
            mode = {true, true, true};
        } else if (name != "empty") {
            std::cerr << "Unknown mode '" << name << "'.\\n";
        }
    }
    return mode;
}

} // namespace

int main(const int argc, char** argv)
{
    const SceneMode mode = ParseMode(argc, argv);
    std::cout << "mode geometry=" << mode.geometry << " hemisphere=" << mode.hemisphereLight
              << " directional=" << mode.directionalLight << std::endl;
    std::unique_ptr<eg::platform::IPlatform> platform = eg::platform::CreatePlatform();
    eg::platform::WindowDesc desc;
    desc.title = "EG Engine Vulkan test";
    desc.width = 640;
    desc.height = 360;
    desc.visible = false;
    std::string error;
    if (!platform->Initialize(desc, error)) {
        std::cerr << "FAIL: platform initialization - " << error << '\n';
        return EXIT_FAILURE;
    }

    const eg::platform::NativeWindow nativeWindow = platform->Handle();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform->GetFramebufferSize(width, height);

    eg::render::DiligentRenderer renderer(eg::render::DiligentBackend::Vulkan);
    if (!renderer.Initialize(nativeWindow.window, width, height)) {
        std::wcerr << L"FAIL: renderer initialization - " << renderer.InitializationError()
                   << L'\n';
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    std::cout << renderer.ActiveBackend() << " initialized on a " << width << 'x' << height
              << " window\n";

    // A small scene: two primitives, one directional light with its shadow
    // map and a hemisphere light, seen from a fixed camera pose.
    eg::Scene scene;
    if (mode.geometry) {
        scene.AddObject(eg::ObjectType::Cube);
        eg::SceneObject& sphere = scene.AddObject(eg::ObjectType::Sphere);
        sphere.transform.position = {2.0F, 0.0F, 0.0F};
    }
    if (mode.directionalLight)
        scene.AddDirectionalLight();
    if (mode.hemisphereLight)
        scene.AddHemisphereLight();
    eg::editor::EditorCamera camera;
    camera.SetPose({0.0F, 1.5F, 6.0F}, {0.0F, 0.0F, -1.0F});

    // Render and present a few frames: the same sequence the editor uses.
    // The flush markers make a Debug-only trap point at the failing call in
    // the CI log.
    for (int frame = 0; frame < 6; ++frame) {
        platform->PumpEvents();
        // No ImGui platform backend yet (imgui_impl_glfw arrives with the
        // editor UI step), so the display size is fed here; on Windows
        // imgui_impl_win32 does this.
        ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        std::cout << "frame " << frame << ": begin" << std::endl;
        renderer.BeginFrame();
        std::cout << "frame " << frame << ": ui begin" << std::endl;
        renderer.BeginUiFrame();
        std::cout << "frame " << frame << ": render scene" << std::endl;
        renderer.RenderScene(scene, camera);
        std::cout << "frame " << frame << ": end" << std::endl;
        renderer.EndFrame();
        std::cout << "frame " << frame << ": done" << std::endl;
    }
    std::cout << renderer.ActiveBackend() << " rendered " << scene.Objects().size()
              << " objects; draw calls in the last frame: " << renderer.Stats().drawCalls
              << '\n';

    renderer.Shutdown();
    platform->Shutdown();
    std::cout << "Vulkan smoke test finished\n";
    return EXIT_SUCCESS;
}
