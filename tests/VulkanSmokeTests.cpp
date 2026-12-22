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
#include <vector>

namespace {

// Scene content switches, so one CI run can bisect a Debug-only trap:
// --mode=empty|geometry|lights|shadows|full (default full).
struct SceneMode {
    bool geometry = false;
    bool hemisphereLight = false;
    bool directionalLight = false;
};

SceneMode ParseMode(const int argc, char** argv)
{
    SceneMode mode{true, true, true};
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        constexpr std::string_view prefix = "--mode=";
        if (argument.substr(0, prefix.size()) != prefix)
            continue;
        const std::string_view name = argument.substr(prefix.size());
        if (name == "empty") {
            mode = {};
        } else if (name == "geometry") {
            mode = {true, false, false};
        } else if (name == "lights") {
            mode = {true, true, false};
        } else if (name == "shadows") {
            mode = {true, false, true};
        } else if (name == "full") {
            mode = {true, true, true};
        } else {
            std::cerr << "Unknown mode '" << name << "'.\n";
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

    // Offscreen render targets (the viewport preview path): create, render
    // into, resize, render again and release.
    eg::render::RenderTargetHandle target = renderer.CreateRenderTarget(320, 180);
    if (target == eg::render::InvalidRenderTargetHandle) {
        std::cerr << "FAIL: render target creation\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    renderer.RenderScene(scene, camera, target);
    if (renderer.RenderTargetTexture(target) == nullptr) {
        std::cerr << "FAIL: render target has no texture view\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    renderer.ResizeRenderTarget(target, 480, 270);
    renderer.RenderScene(scene, camera, target);
    renderer.DestroyRenderTarget(target);
    std::cout << "offscreen render target round trip finished\n";

    // Pixel probe: the same scene rendered with and without the shadow
    // caster. A real shadow can only darken a pixel, and it has to darken
    // some - the expectation comes from the shadow math, not a screenshot.
    eg::Scene probeScene;
    eg::SceneObject& ground = probeScene.AddObject(eg::ObjectType::Plane);
    ground.transform.scale = {20.0F, 1.0F, 20.0F};
    const std::uint64_t casterId = probeScene.AddObject(eg::ObjectType::Cube).id;
    probeScene.FindObject(casterId)->transform.position = {0.0F, 1.0F, 0.0F};
    probeScene.FindObject(casterId)->transform.scale = {2.0F, 2.0F, 2.0F};
    // An angled sun so the shadow lands on the visible ground plane.
    const std::uint64_t sunId = probeScene.AddDirectionalLight();
    probeScene.FindObject(sunId)->transform.rotation = {50.0F, 30.0F, 0.0F};
    probeScene.AddHemisphereLight();
    eg::editor::EditorCamera probeCamera;
    probeCamera.SetPose({0.0F, 6.0F, 9.0F}, {0.0F, -0.55F, -1.0F});

    eg::render::RenderTargetHandle probeTarget = renderer.CreateRenderTarget(320, 180);
    if (probeTarget == eg::render::InvalidRenderTargetHandle) {
        std::cerr << "FAIL: probe target creation\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    probeScene.FindObject(casterId)->castShadow = true;
    renderer.RenderScene(probeScene, probeCamera, probeTarget);
    std::vector<std::uint8_t> withShadow;
    if (!renderer.ReadRenderTargetImage(probeTarget, withShadow)) {
        std::cerr << "FAIL: could not read the shadow probe image\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    probeScene.FindObject(casterId)->castShadow = false;
    renderer.RenderScene(probeScene, probeCamera, probeTarget);
    std::vector<std::uint8_t> withoutShadow;
    if (!renderer.ReadRenderTargetImage(probeTarget, withoutShadow)) {
        std::cerr << "FAIL: could not read the unshadowed probe image\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    renderer.DestroyRenderTarget(probeTarget);

    int darkened = 0;
    int brightened = 0;
    bool hasVariation = false;
    for (std::size_t index = 0; index + 3 < withShadow.size() &&
                               index + 3 < withoutShadow.size(); index += 4) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const int withValue = withShadow[index + channel];
            const int withoutValue = withoutShadow[index + channel];
            if (withValue < withoutValue - 2) ++darkened;
            if (withValue > withoutValue + 2) ++brightened;
            if (withValue != withShadow[channel]) hasVariation = true;
        }
    }
    std::cout << "shadow probe: pixels " << withShadow.size() / 4 << ", darkened " << darkened
              << ", brightened " << brightened << std::endl;
    if (withShadow.empty() || withoutShadow.empty() || !hasVariation) {
        std::cerr << "FAIL: the probe image is empty or a single color\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    if (darkened < 50 || brightened > darkened / 10) {
        std::cerr << "FAIL: the shadow probe expected darkening only, with a real shadow\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    std::cout << "shadow probe finished\n";

    // Winding probe: with the camera inside a cube, the culled result must be
    // identical for a normal and a mirrored (negative determinant) scale -
    // a mirror must not turn the object inside-out.
    eg::Scene insideScene;
    const std::uint64_t insideId = insideScene.AddObject(eg::ObjectType::Cube).id;
    insideScene.FindObject(insideId)->transform.scale = {2.0F, 2.0F, 2.0F};
    insideScene.AddHemisphereLight();
    eg::editor::EditorCamera insideCamera;
    insideCamera.SetPose({0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, -1.0F});
    eg::render::RenderTargetHandle insideTarget = renderer.CreateRenderTarget(160, 90);
    if (insideTarget == eg::render::InvalidRenderTargetHandle) {
        std::cerr << "FAIL: winding probe target creation\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }
    renderer.RenderScene(insideScene, insideCamera, insideTarget);
    std::vector<std::uint8_t> insideNormal;
    renderer.ReadRenderTargetImage(insideTarget, insideNormal);
    insideScene.FindObject(insideId)->transform.scale = {-2.0F, 2.0F, 2.0F};
    renderer.RenderScene(insideScene, insideCamera, insideTarget);
    std::vector<std::uint8_t> insideMirrored;
    renderer.ReadRenderTargetImage(insideTarget, insideMirrored);
    renderer.DestroyRenderTarget(insideTarget);
    int windingDifferences = 0;
    for (std::size_t index = 0; index + 3 < insideNormal.size() &&
                               index + 3 < insideMirrored.size(); index += 4) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            if (std::abs(insideNormal[index + channel] - insideMirrored[index + channel]) > 2)
                ++windingDifferences;
        }
    }
    std::cout << "winding probe: differing channels " << windingDifferences << std::endl;
    if (insideNormal.empty() || insideMirrored.empty() || windingDifferences != 0) {
        std::cerr << "FAIL: a mirrored object renders differently from the normal one\n";
        renderer.Shutdown();
        platform->Shutdown();
        return EXIT_FAILURE;
    }

    // Window resize: the swap chain follows the platform window, the next
    // frame renders at the new size.
    platform->SetWindowSize(800, 480);
    std::uint32_t resizedWidth = width;
    std::uint32_t resizedHeight = height;
    for (int attempt = 0; attempt < 50 && resizedWidth == width && resizedHeight == height;
         ++attempt) {
        platform->PumpEvents();
        platform->GetFramebufferSize(resizedWidth, resizedHeight);
    }
    width = resizedWidth;
    height = resizedHeight;
    std::cout << "resized window to " << width << 'x' << height << std::endl;
    renderer.Resize(width, height);
    ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    renderer.BeginFrame();
    renderer.BeginUiFrame();
    renderer.RenderScene(scene, camera);
    renderer.EndFrame();
    std::cout << "frame after resize finished\n";

    renderer.Shutdown();
    platform->Shutdown();
    std::cout << "Vulkan smoke test finished\n";
    return EXIT_SUCCESS;
}
