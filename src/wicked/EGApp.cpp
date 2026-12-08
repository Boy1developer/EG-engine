#include "EGApp.hpp"

#include "WickedImGui.hpp"

#include <imgui.h>
#include <backends/imgui_impl_win32.h>

#include <algorithm>
#include <cmath>

namespace eg::wicked {

using namespace wi::ecs;
using namespace wi::scene;

namespace {
constexpr float kMinPitch = -1.5F;
constexpr float kMaxPitch = 1.5F;
}  // namespace

EditorApp::~EditorApp() {
    if (imguiReady_) {
        ImGuiRendererShutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
}

void EditorApp::Initialize() {
#ifdef EG_WICKED_SHADER_SOURCE_DIR
    // Wicked compiles its shaders at run time; point it at the sources inside the submodule.
    wi::renderer::SetShaderSourcePath(EG_WICKED_SHADER_SOURCE_DIR);
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = "eg_editor_layout.ini";
    ImGui::StyleColorsDark();
    io.Fonts->AddFontDefault();
    ImGui_ImplWin32_Init(window);

    wi::Application::Initialize();

    // Hide Wicked's built-in overlays; EG draws its own panels.
    infoDisplay.active = false;
    infoDisplay.watermark = false;
    infoDisplay.fpsinfo = false;
    infoDisplay.resolution = false;
    infoDisplay.heap_allocation_counter = false;

    ImGuiRendererInit();
    imguiReady_ = true;

    renderer_.init(canvas);
    renderer_.Load();

    wi::backlog::Lock();
    ActivatePath(&renderer_);
}

void EditorApp::Compose(wi::graphics::CommandList cmd) {
    wi::Application::Compose(cmd);
    ImGui::Render();
    ImGuiRendererRender(cmd);
}

void EditorRenderPath::Load() {
    wi::eventhandler::SetVSync(true);
    setFXAAEnabled(true);
    BuildStarterScene();
    RenderPath3D::Load();
}

void EditorRenderPath::BuildStarterScene() {
    Scene& scene = wi::scene::GetScene();
    wi::renderer::ClearWorld(scene);

    scene.weather = WeatherComponent();
    scene.weather.horizon = XMFLOAT3(0.62F, 0.72F, 0.86F);
    scene.weather.zenith = XMFLOAT3(0.25F, 0.42F, 0.72F);
    scene.weather.ambient = XMFLOAT3(0.25F, 0.25F, 0.3F);

    const Entity ground = scene.Entity_CreatePlane("Ground");
    if (TransformComponent* t = scene.transforms.GetComponent(ground)) {
        t->Scale(XMFLOAT3(10.0F, 1.0F, 10.0F));
        t->UpdateTransform();
    }
    if (MaterialComponent* material = scene.materials.GetComponent(ground)) {
        material->baseColor = XMFLOAT4(0.30F, 0.32F, 0.36F, 1.0F);
        material->roughness = 0.9F;
    }

    const Entity cube = scene.Entity_CreateCube("Cube");
    if (TransformComponent* t = scene.transforms.GetComponent(cube)) {
        t->Translate(XMFLOAT3(0.0F, 1.0F, 0.0F));  // the cube mesh spans -1..1
        t->UpdateTransform();
    }
    if (MaterialComponent* material = scene.materials.GetComponent(cube)) {
        material->baseColor = XMFLOAT4(0.90F, 0.42F, 0.12F, 1.0F);
        material->roughness = 0.35F;
    }

    // A Wicked directional light shines along its local +Y axis. Roll 2.2 rad points that axis
    // down from above the scene; the Z rotation tilts it sideways so the cube has side shading.
    const Entity sun = scene.Entity_CreateLight("Sun", XMFLOAT3(0, 0, 0), XMFLOAT3(1.0F, 0.96F, 0.9F), 10.0F, 10.0F,
                                                LightComponent::DIRECTIONAL);
    if (LightComponent* light = scene.lights.GetComponent(sun))
        light->SetCastShadow(true);
    if (TransformComponent* t = scene.transforms.GetComponent(sun)) {
        t->RotateRollPitchYaw(XMFLOAT3(2.2F, 0.0F, 0.7F));
        t->UpdateTransform();
    }

    selected_ = cube;
}

void EditorRenderPath::UpdateCamera() {
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantCaptureMouse) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            yaw_ += io.MouseDelta.x * 0.005F;
            pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.005F, kMinPitch, kMaxPitch);
        }
        if (io.MouseWheel != 0.0F)
            distance_ = std::clamp(distance_ * (1.0F - io.MouseWheel * 0.1F), 1.5F, 60.0F);
    }

    // Left-handed: forward = (sin(yaw)cos(pitch), -sin(pitch), cos(yaw)cos(pitch)); the camera
    // orbits the origin and looks at it.
    const float cp = std::cos(pitch_);
    const XMFLOAT3 forward(std::sin(yaw_) * cp, -std::sin(pitch_), std::cos(yaw_) * cp);
    const XMFLOAT3 target(0.0F, 1.0F, 0.0F);

    TransformComponent transform;
    XMFLOAT4 rotation;
    XMStoreFloat4(&rotation, XMQuaternionRotationRollPitchYaw(pitch_, yaw_, 0.0F));
    transform.Rotate(rotation);
    transform.Translate(XMFLOAT3(target.x - forward.x * distance_, target.y - forward.y * distance_,
                                 target.z - forward.z * distance_));
    transform.UpdateTransform();
    wi::scene::GetCamera().TransformCamera(transform);
}

void EditorRenderPath::DrawPanels() {
    Scene& scene = wi::scene::GetScene();

    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

    if (ImGui::Begin("Hierarchy")) {
        for (size_t i = 0; i < scene.names.GetCount(); ++i) {
            const Entity entity = scene.names.GetEntity(i);
            const std::string& name = scene.names[i].name;
            ImGui::PushID(static_cast<int>(entity));
            if (ImGui::Selectable(name.empty() ? "(unnamed)" : name.c_str(), entity == selected_))
                selected_ = entity;
            ImGui::PopID();
        }
    }
    ImGui::End();

    if (ImGui::Begin("Stats")) {
        ImGui::Text("%.1f FPS (%.2f ms)", ImGui::GetIO().Framerate, 1000.0F / std::max(ImGui::GetIO().Framerate, 0.001F));
        ImGui::Separator();
        ImGui::Text("Objects: %zu  Meshes: %zu", scene.objects.GetCount(), scene.meshes.GetCount());
        const CameraComponent& camera = wi::scene::GetCamera();
        ImGui::Text("Eye %.1f %.1f %.1f", camera.Eye.x, camera.Eye.y, camera.Eye.z);
        ImGui::Text("At  %.1f %.1f %.1f", camera.At.x, camera.At.y, camera.At.z);
        ImGui::Separator();
        ImGui::TextUnformatted("Right mouse drag: orbit");
        ImGui::TextUnformatted("Mouse wheel: zoom");
    }
    ImGui::End();
}

void EditorRenderPath::Update(float dt) {
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    UpdateCamera();
    DrawPanels();

    RenderPath3D::Update(dt);
}

}  // namespace eg::wicked
