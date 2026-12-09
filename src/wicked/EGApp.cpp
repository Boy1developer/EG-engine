#include "EGApp.hpp"

#include "BootLog.hpp"
#include "EditorIcons.hpp"
#include "EditorTheme.hpp"
#include "WickedImGui.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_win32.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace eg::wicked {

using namespace wi::ecs;
using namespace wi::scene;

namespace fs = std::filesystem;

namespace {

constexpr float kMinPitch = -1.5F;
constexpr float kMaxPitch = 1.5F;
constexpr const char* kLayoutFile = "eg_editor_layout_v2.ini";
constexpr float kIconFontSize = 13.0F;

std::string ToLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

// DirectXMath builds XMMatrixRotationRollPitchYaw as Rz * Rx * Ry for row vectors, so the
// rotation part reads back as pitch from -m32, yaw from (m31, m33) and roll from (m12, m22).
XMFLOAT3 EulerFromQuaternion(const XMFLOAT4& quaternion) {
    XMFLOAT4X4 matrix;
    XMStoreFloat4x4(&matrix, XMMatrixRotationQuaternion(XMLoadFloat4(&quaternion)));

    const float pitch = std::asin(std::clamp(-matrix._32, -1.0F, 1.0F));
    float yaw = 0.0F;
    float roll = 0.0F;
    if (std::fabs(matrix._32) < 0.9999F) {
        yaw = std::atan2(matrix._31, matrix._33);
        roll = std::atan2(matrix._12, matrix._22);
    } else {
        roll = std::atan2(-matrix._21, matrix._11);
    }
    return XMFLOAT3(pitch, yaw, roll);
}

XMFLOAT4 QuaternionFromEuler(const XMFLOAT3& euler) {
    XMFLOAT4 quaternion;
    XMStoreFloat4(&quaternion,
                  XMQuaternionRotationMatrix(XMMatrixRotationRollPitchYaw(euler.x, euler.y, euler.z)));
    return quaternion;
}

const char* EntityIcon(const Scene& scene, Entity entity) {
    if (scene.lights.Contains(entity))
        return EG_ICON_LIGHT;
    if (scene.cameras.Contains(entity))
        return EG_ICON_CAMERA;
    if (scene.objects.Contains(entity))
        return EG_ICON_CUBE;
    return EG_ICON_LAYER_GROUP;
}

std::string EntityName(const Scene& scene, Entity entity) {
    if (const NameComponent* name = scene.names.GetComponent(entity))
        return name->name.empty() ? std::string("(unnamed)") : name->name;
    return "(unnamed)";
}

}  // namespace

EditorApp::~EditorApp() {
    if (imguiReady_) {
        ImGuiRendererShutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
}

void EditorApp::Initialize() {
    BootLog("Initialize: enter");

    // Keep the engine log next to the executable: the Output panel shows the same text, but a
    // file survives a crash and can be attached to a bug report.
    wi::backlog::SetLogFile("eg_engine.log");

#ifdef EG_WICKED_SHADER_SOURCE_DIR
    // Wicked compiles its shaders at run time; point it at the sources inside the submodule.
    wi::renderer::SetShaderSourcePath(EG_WICKED_SHADER_SOURCE_DIR);
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = kLayoutFile;
    ImGui::StyleColorsDark();
    ApplyEditorTheme();
    BootLog("Initialize: ImGui context created");

    // Default UI font plus the icon font merged into it.
    io.Fonts->AddFontDefault();
    if (fs::exists("fa-solid-900.ttf")) {
        ImFontConfig config;
        config.MergeMode = true;
        config.PixelSnapH = true;
        config.GlyphMinAdvanceX = kIconFontSize;
        static const ImWchar icon_ranges[] = {0xF000, 0xF8FF, 0};
        if (io.Fonts->AddFontFromFileTTF("fa-solid-900.ttf", kIconFontSize, &config, icon_ranges) == nullptr)
            BootLog("Initialize: icon font was rejected");
        else
            BootLog("Initialize: icon font merged");
    } else {
        BootLog("Initialize: icon font file missing");
    }

    ImGui_ImplWin32_Init(window);
    BootLog("Initialize: ImGui win32 backend ready");

    // Wicked starts initializing its systems on worker threads and returns immediately. The
    // window shows its log screen until that finishes; StartEditor() is called from the first
    // Compose() after it is done.
    wi::Application::Initialize();
    BootLog("Initialize: Wicked initialization started");
}

void EditorApp::StartEditor() {
    BootLog("StartEditor: enter");

    // Hide Wicked's built-in overlays; EG draws its own panels.
    infoDisplay.active = false;
    infoDisplay.watermark = false;
    infoDisplay.fpsinfo = false;
    infoDisplay.resolution = false;
    infoDisplay.heap_allocation_counter = false;

    const bool imgui_ok = ImGuiRendererInit();
    imguiReady_ = true;
    BootLog(imgui_ok ? "StartEditor: ImGui renderer ready" : "StartEditor: ImGui renderer FAILED");

    renderer_.init(canvas);
    renderer_.Load();
    BootLog("StartEditor: render path loaded");

    wi::backlog::Lock();
    ActivatePath(&renderer_);
    BootLog("StartEditor: editor path activated");
}

void EditorApp::Update(float dt) {
    // The editor is created from Update() and not from Compose(): creating textures, shaders and
    // the render path submits engine command lists internally, and Compose() runs inside the
    // final render pass that still has the swap chain's command list open. Submitting during it
    // presented a half recorded frame and DX12 answered with DXGI_ERROR_INVALID_CALL (device
    // removed). Update() runs before any command list of the frame is opened.
    if (!editorStarted_) {
        static const auto boot_time = std::chrono::steady_clock::now();
        bool ready = wi::initializer::IsInitializeFinished();
        if (!ready) {
            ready = std::chrono::steady_clock::now() - boot_time >= std::chrono::seconds(30);
            if (ready && !start_reported_) {
                start_reported_ = true;
                BootLog("Update: Wicked initialization did not finish in 30 seconds, starting anyway");
            }
        }
        if (ready) {
            StartEditor();
            editorStarted_ = true;
        }
    }

    // Wicked keeps drawing its own log screen while initialization is still running.
    wi::Application::Update(dt);
}

void EditorApp::Compose(wi::graphics::CommandList cmd) {
    wi::Application::Compose(cmd);

    if (!editorStarted_)
        return;

    frame_count_++;
    if (frame_count_ <= 3)
        BootLog(("Compose: frame " + std::to_string(frame_count_) + " starting").c_str());

    renderer_.RenderImGui(cmd);

    if (frame_count_ <= 3)
        BootLog(("Compose: frame " + std::to_string(frame_count_) + " done").c_str());
}

void EditorRenderPath::Load() {
    // Diagnostics: ui-only draws the editor shell on a plain 2D render path so the 3D scene can
    // be ruled out, and no-imgui closes each Dear ImGui frame without submitting any GPU work so
    // the 3D scene can be tested on its own.
    ui_only_ = wi::arguments::HasArgument("ui-only") || wi::arguments::HasArgument("uionly");
    BootLog(ui_only_ ? "Load: ui-only, the 3D render path is not used"
                     : "Load: full 3D render path");

    rebuild_layout_ = !fs::exists(kLayoutFile);

    wi::eventhandler::SetVSync(true);
    setFXAAEnabled(true);
    BuildStarterScene();
    BootLog("Load: starter scene built");
    if (ui_only_)
        RenderPath2D::Load();
    else
        RenderPath3D::Load();
    BootLog("Load: render path loaded");
}

void EditorRenderPath::PreRender() {
    if (ui_only_) {
        RenderPath2D::PreRender();
        return;
    }
    RenderPath3D::PreRender();
}

void EditorRenderPath::Render() const {
    if (ui_only_) {
        RenderPath2D::Render();
        return;
    }
    RenderPath3D::Render();
}

void EditorRenderPath::Compose(wi::graphics::CommandList cmd) const {
    if (ui_only_) {
        RenderPath2D::Compose(cmd);
        return;
    }
    RenderPath3D::Compose(cmd);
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

void EditorRenderPath::AddEntity(NewEntity kind) {
    Scene& scene = wi::scene::GetScene();
    Entity entity = INVALID_ENTITY;

    switch (kind) {
    case NewEntity::Cube: {
        entity = scene.Entity_CreateCube("Cube");
        if (TransformComponent* t = scene.transforms.GetComponent(entity)) {
            t->Translate(XMFLOAT3(0.0F, 1.0F, 0.0F));
            t->SetDirty();
        }
        if (MaterialComponent* material = scene.materials.GetComponent(entity)) {
            material->baseColor = XMFLOAT4(0.90F, 0.42F, 0.12F, 1.0F);
            material->roughness = 0.35F;
            material->SetDirty();
        }
        break;
    }
    case NewEntity::Plane: {
        entity = scene.Entity_CreatePlane("Plane");
        if (TransformComponent* t = scene.transforms.GetComponent(entity)) {
            t->Scale(XMFLOAT3(10.0F, 1.0F, 10.0F));
            t->SetDirty();
        }
        if (MaterialComponent* material = scene.materials.GetComponent(entity)) {
            material->baseColor = XMFLOAT4(0.30F, 0.32F, 0.36F, 1.0F);
            material->roughness = 0.9F;
            material->SetDirty();
        }
        break;
    }
    case NewEntity::Light: {
        entity = scene.Entity_CreateLight("Light", XMFLOAT3(0, 0, 0), XMFLOAT3(1.0F, 0.96F, 0.9F), 10.0F, 10.0F,
                                         LightComponent::DIRECTIONAL);
        if (LightComponent* light = scene.lights.GetComponent(entity))
            light->SetCastShadow(true);
        if (TransformComponent* t = scene.transforms.GetComponent(entity)) {
            t->RotateRollPitchYaw(XMFLOAT3(2.2F, 0.0F, 0.7F));
            t->SetDirty();
        }
        break;
    }
    }

    if (entity != INVALID_ENTITY)
        selected_ = entity;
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

void EditorRenderPath::DrawEditorUI() {
    DrawMenuBar();
    DrawDockSpace();

    if (show_scene_)
        DrawScenePanel();
    if (show_inspector_)
        DrawInspectorPanel();
    if (show_filesystem_)
        DrawFileSystemPanel();
    if (show_output_)
        DrawOutputPanel();
    if (show_stats_)
        DrawStatsPanel();
}

void EditorRenderPath::DrawMenuBar() {
    if (!ImGui::BeginMainMenuBar())
        return;

    if (ImGui::BeginMenu("Scene")) {
        if (ImGui::MenuItem(EG_ICON_CUBE "  Add Cube"))
            AddEntity(NewEntity::Cube);
        if (ImGui::MenuItem(EG_ICON_CUBES "  Add Plane"))
            AddEntity(NewEntity::Plane);
        if (ImGui::MenuItem(EG_ICON_LIGHT "  Add Light"))
            AddEntity(NewEntity::Light);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Project")) {
        ImGui::MenuItem(EG_ICON_SAVE "  Save Scene", nullptr, false, false);
        ImGui::MenuItem(EG_ICON_FOLDER "  Open Scene", nullptr, false, false);
        ImGui::Separator();
        ImGui::TextDisabled("Scene serialization comes in a later milestone");
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Scene", nullptr, &show_scene_) && show_scene_)
            rebuild_layout_ = true;
        if (ImGui::MenuItem("Inspector", nullptr, &show_inspector_) && show_inspector_)
            rebuild_layout_ = true;
        if (ImGui::MenuItem("FileSystem", nullptr, &show_filesystem_) && show_filesystem_)
            rebuild_layout_ = true;
        if (ImGui::MenuItem("Output", nullptr, &show_output_) && show_output_)
            rebuild_layout_ = true;
        if (ImGui::MenuItem("Stats", nullptr, &show_stats_) && show_stats_)
            rebuild_layout_ = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Reset Layout"))
            rebuild_layout_ = true;
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Help")) {
        ImGui::TextDisabled("EG Engine 0.1");
        ImGui::TextDisabled("Rendering and scene by Wicked Engine");
        ImGui::EndMenu();
    }

    // Godot-style transport controls, right aligned and disabled until play mode exists.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float height = ImGui::GetFrameHeight();
    const float width = height * 1.3F;
    const float group = width * 4.0F + style.ItemSpacing.x * 3.0F;
    const float group_x = ImGui::GetWindowWidth() - group - 12.0F;

    char fps[64];
    std::snprintf(fps, sizeof(fps), "%.0f FPS", ImGui::GetIO().Framerate);
    ImGui::SameLine(std::max(group_x - ImGui::CalcTextSize(fps).x - 16.0F, 0.0F));
    ImGui::TextDisabled("%s", fps);

    ImGui::SameLine(std::max(group_x, 0.0F));
    ImGui::BeginDisabled(true);
    ImGui::Button(EG_ICON_PLAY, ImVec2(width, height));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Play mode arrives with the physics milestone");
    ImGui::SameLine();
    ImGui::Button(EG_ICON_PAUSE, ImVec2(width, height));
    ImGui::SameLine();
    ImGui::Button(EG_ICON_STEP, ImVec2(width, height));
    ImGui::SameLine();
    ImGui::Button(EG_ICON_STOP, ImVec2(width, height));
    ImGui::EndDisabled();

    ImGui::EndMainMenuBar();
}

void EditorRenderPath::DrawDockSpace() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));

    const ImGuiWindowFlags host_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground;

    ImGui::Begin("##EGDockHost", nullptr, host_flags);
    ImGui::PopStyleVar(3);

    dockspace_id_ = ImGui::GetID("EGDockSpace");
    ImGui::DockSpace(dockspace_id_, ImVec2(0.0F, 0.0F), ImGuiDockNodeFlags_PassthruCentralNode);

    if (rebuild_layout_) {
        BuildDefaultLayout();
        rebuild_layout_ = false;
    }

    ImGui::End();
}

void EditorRenderPath::BuildDefaultLayout() {
    ImGuiID center = dockspace_id_;
    ImGui::DockBuilderRemoveNode(center);
    ImGui::DockBuilderAddNode(center, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(center, ImGui::GetMainViewport()->WorkSize);

    ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20F, nullptr, &center);
    ImGuiID left_bottom = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.45F, nullptr, &left);
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24F, nullptr, &center);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.25F, nullptr, &center);

    if (show_scene_)
        ImGui::DockBuilderDockWindow("Scene", left);
    if (show_filesystem_)
        ImGui::DockBuilderDockWindow("FileSystem", left_bottom);
    if (show_inspector_)
        ImGui::DockBuilderDockWindow("Inspector", right);
    if (show_output_)
        ImGui::DockBuilderDockWindow("Output", bottom);
    if (show_stats_)
        ImGui::DockBuilderDockWindow("Stats", bottom);

    ImGui::DockBuilderFinish(dockspace_id_);
}

void EditorRenderPath::DrawScenePanel() {
    Scene& scene = wi::scene::GetScene();

    if (!ImGui::Begin("Scene", &show_scene_)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button(EG_ICON_PLUS))
        ImGui::OpenPopup("##add_entity");
    ImGui::SetItemTooltip("Add entity");
    if (ImGui::BeginPopup("##add_entity")) {
        if (ImGui::MenuItem(EG_ICON_CUBE "  Cube"))
            AddEntity(NewEntity::Cube);
        if (ImGui::MenuItem(EG_ICON_CUBES "  Plane"))
            AddEntity(NewEntity::Plane);
        if (ImGui::MenuItem(EG_ICON_LIGHT "  Light"))
            AddEntity(NewEntity::Light);
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputTextWithHint("##scene_filter", EG_ICON_SEARCH "  Filter", scene_filter_, sizeof(scene_filter_));
    ImGui::Separator();

    std::unordered_set<Entity> named;
    for (size_t i = 0; i < scene.names.GetCount(); ++i)
        named.insert(scene.names.GetEntity(i));

    std::unordered_map<Entity, std::vector<Entity>> children;
    std::unordered_set<Entity> has_parent;
    for (size_t i = 0; i < scene.hierarchy.GetCount(); ++i) {
        const Entity entity = scene.hierarchy.GetEntity(i);
        const Entity parent = scene.hierarchy[i].parentID;
        if (parent != INVALID_ENTITY && named.count(parent)) {
            children[parent].push_back(entity);
            has_parent.insert(entity);
        }
    }

    std::vector<Entity> roots;
    for (size_t i = 0; i < scene.names.GetCount(); ++i) {
        const Entity entity = scene.names.GetEntity(i);
        if (!has_parent.count(entity))
            roots.push_back(entity);
    }

    const std::string filter = ToLower(scene_filter_);
    std::function<bool(Entity)> matches = [&](Entity entity) -> bool {
        if (filter.empty())
            return true;
        if (ToLower(EntityName(scene, entity)).find(filter) != std::string::npos)
            return true;
        const auto it = children.find(entity);
        if (it != children.end()) {
            for (const Entity child : it->second) {
                if (matches(child))
                    return true;
            }
        }
        return false;
    };

    std::function<void(Entity)> draw_node = [&](Entity entity) {
        if (!matches(entity))
            return;

        const auto it = children.find(entity);
        const bool has_children = it != children.end() && !it->second.empty();

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                                   ImGuiTreeNodeFlags_DefaultOpen;
        if (!has_children)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (entity == selected_)
            flags |= ImGuiTreeNodeFlags_Selected;

        const std::string label = std::string(EntityIcon(scene, entity)) + "  " + EntityName(scene, entity);
        const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "%s",
                                            label.c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            selected_ = entity;

        if (open && has_children) {
            for (const Entity child : it->second)
                draw_node(child);
            ImGui::TreePop();
        }
    };

    for (const Entity root : roots)
        draw_node(root);

    if (roots.empty())
        ImGui::TextDisabled("The scene is empty. Use + to add an entity.");

    ImGui::End();
}

void EditorRenderPath::DrawInspectorPanel() {
    Scene& scene = wi::scene::GetScene();

    if (!ImGui::Begin("Inspector", &show_inspector_)) {
        ImGui::End();
        return;
    }

    if (selected_ == INVALID_ENTITY || !scene.names.Contains(selected_)) {
        ImGui::TextDisabled("Select an entity in the Scene panel.");
        ImGui::End();
        return;
    }

    if (rename_entity_ != selected_) {
        rename_entity_ = selected_;
        const NameComponent* name = scene.names.GetComponent(selected_);
        std::snprintf(rename_buffer_, sizeof(rename_buffer_), "%s", name != nullptr ? name->name.c_str() : "");
    }

    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputText("##entity_name", rename_buffer_, sizeof(rename_buffer_))) {
        if (NameComponent* name = scene.names.GetComponent(selected_))
            name->name = rename_buffer_;
    }

    if (TransformComponent* transform = scene.transforms.GetComponent(selected_)) {
        if (ImGui::CollapsingHeader(EG_ICON_MOVE "  Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
            bool changed = false;
            ImGui::PushItemWidth(-90.0F);
            changed |= ImGui::DragFloat3("Position", &transform->translation_local.x, 0.05F, 0.0F, 0.0F, "%.2f");

            const XMFLOAT3 euler = EulerFromQuaternion(transform->rotation_local);
            float degrees[3] = {XMConvertToDegrees(euler.x), XMConvertToDegrees(euler.y),
                                XMConvertToDegrees(euler.z)};
            if (ImGui::DragFloat3("Rotation", degrees, 0.5F, -360.0F, 360.0F, "%.1f")) {
                transform->rotation_local =
                    QuaternionFromEuler(XMFLOAT3(XMConvertToRadians(degrees[0]), XMConvertToRadians(degrees[1]),
                                                 XMConvertToRadians(degrees[2])));
                changed = true;
            }

            changed |= ImGui::DragFloat3("Scale", &transform->scale_local.x, 0.05F, 0.0F, 0.0F, "%.2f");
            ImGui::PopItemWidth();
            if (changed)
                transform->SetDirty();
        }
    }

    if (MaterialComponent* material = scene.materials.GetComponent(selected_)) {
        if (ImGui::CollapsingHeader(EG_ICON_SLIDERS "  Material", ImGuiTreeNodeFlags_DefaultOpen)) {
            bool changed = false;
            ImGui::PushItemWidth(-90.0F);
            changed |= ImGui::ColorEdit4("Base color", &material->baseColor.x);
            changed |= ImGui::SliderFloat("Roughness", &material->roughness, 0.0F, 1.0F);
            changed |= ImGui::SliderFloat("Metalness", &material->metalness, 0.0F, 1.0F);
            ImGui::PopItemWidth();
            if (changed)
                material->SetDirty();
        }
    }

    if (LightComponent* light = scene.lights.GetComponent(selected_)) {
        if (ImGui::CollapsingHeader(EG_ICON_LIGHT "  Light", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushItemWidth(-90.0F);
            ImGui::ColorEdit4("Color", &light->color.x);
            ImGui::DragFloat("Intensity", &light->intensity, 0.1F, 0.0F, 100000.0F, "%.2f");
            bool cast_shadow = light->IsCastingShadow();
            if (ImGui::Checkbox("Cast shadow", &cast_shadow))
                light->SetCastShadow(cast_shadow);
            ImGui::PopItemWidth();
        }
    }

    ImGui::End();
}

void EditorRenderPath::DrawFileSystemPanel() {
    // Directory listings are cached per folder so a deep Content tree is walked once, not
    // every frame. The Refresh button drops the cache after files change on disk.
    struct Entry {
        std::string name;
        bool is_dir = false;
    };
    static std::unordered_map<std::string, std::vector<Entry>> cache;

    if (!ImGui::Begin("FileSystem", &show_filesystem_)) {
        ImGui::End();
        return;
    }

    std::error_code error;
    fs::path root = fs::current_path(error);
    if (fs::exists("Content", error))
        root = fs::absolute("Content", error);

    if (ImGui::Button(EG_ICON_REFRESH)) {
        cache.clear();
    }
    ImGui::SetItemTooltip("Refresh");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", root.string().c_str());
    ImGui::Separator();

    const auto list = [](const fs::path& directory) -> const std::vector<Entry>& {
        const std::string key = directory.string();
        const auto cached = cache.find(key);
        if (cached != cache.end())
            return cached->second;

        std::vector<Entry> entries;
        std::error_code ec;
        fs::directory_iterator iterator(directory, fs::directory_options::skip_permission_denied, ec);
        const fs::directory_iterator end;
        while (!ec && iterator != end) {
            const fs::path& path = iterator->path();
            const std::string name = path.filename().string();
            std::error_code entry_error;
            const bool is_dir = iterator->is_directory(entry_error);
            if (!name.empty() && name.front() != '.')
                entries.push_back({name, is_dir});
            iterator.increment(ec);
        }

        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.is_dir != b.is_dir)
                return a.is_dir;
            return a.name < b.name;
        });
        return cache.emplace(key, std::move(entries)).first->second;
    };

    std::function<void(const fs::path&, int)> draw_directory = [&](const fs::path& directory, int depth) {
        for (const Entry& entry : list(directory)) {
            ImGui::PushID((directory / entry.name).string().c_str());
            if (entry.is_dir) {
                const bool open = ImGui::TreeNodeEx("##dir", ImGuiTreeNodeFlags_OpenOnArrow |
                                                                 ImGuiTreeNodeFlags_SpanAvailWidth,
                                                    "%s  %s", EG_ICON_FOLDER, entry.name.c_str());
                if (open) {
                    if (depth < 8)
                        draw_directory(directory / entry.name, depth + 1);
                    ImGui::TreePop();
                }
            } else {
                ImGui::TreeNodeEx("##file", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                                                ImGuiTreeNodeFlags_SpanAvailWidth,
                                  "%s  %s", EG_ICON_FILE, entry.name.c_str());
            }
            ImGui::PopID();
        }
    };

    if (ImGui::BeginChild("##files", ImVec2(0.0F, 0.0F))) {
        if (list(root).empty())
            ImGui::TextDisabled("Empty folder. Run the editor next to a Content directory.");
        else
            draw_directory(root, 0);
    }
    ImGui::EndChild();

    ImGui::End();
}

void EditorRenderPath::DrawOutputPanel() {
    if (!ImGui::Begin("Output", &show_output_)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button(EG_ICON_TRASH))
        wi::backlog::clear();
    ImGui::SetItemTooltip("Clear output");
    ImGui::SameLine();
    ImGui::TextDisabled("%.1f FPS", ImGui::GetIO().Framerate);

    const std::string text = wi::backlog::getText();

    if (ImGui::BeginChild("##output_text", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0F, 1.0F));
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopStyleVar();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0F)
            ImGui::SetScrollHereY(1.0F);
    }
    ImGui::EndChild();

    ImGui::End();
}

void EditorRenderPath::DrawStatsPanel() {
    Scene& scene = wi::scene::GetScene();

    if (!ImGui::Begin("Stats", &show_stats_)) {
        ImGui::End();
        return;
    }

    ImGui::Text("%.1f FPS (%.2f ms)", ImGui::GetIO().Framerate, 1000.0F / std::max(ImGui::GetIO().Framerate, 0.001F));
    ImGui::Separator();
    ImGui::Text("Objects: %zu  Meshes: %zu", scene.objects.GetCount(), scene.meshes.GetCount());
    const CameraComponent& camera = wi::scene::GetCamera();
    ImGui::Text("Eye %.1f %.1f %.1f", camera.Eye.x, camera.Eye.y, camera.Eye.z);
    ImGui::Text("At  %.1f %.1f %.1f", camera.At.x, camera.At.y, camera.At.z);
    ImGui::Separator();
    ImGui::TextUnformatted("Right mouse drag: orbit");
    ImGui::TextUnformatted("Mouse wheel: zoom");

    ImGui::End();
}

void EditorRenderPath::Update(float dt) {
    static bool logged = false;
    if (!logged) {
        logged = true;
        BootLog("Update: first editor frame");
    }

    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    imgui_frame_open_ = true;

    UpdateCamera();
    DrawEditorUI();

    if (ui_only_)
        RenderPath2D::Update(dt);
    else
        RenderPath3D::Update(dt);
}

void EditorRenderPath::RenderImGui(wi::graphics::CommandList cmd) {
    if (!imgui_frame_open_)
        return;
    imgui_frame_open_ = false;

    if (wi::arguments::HasArgument("no-imgui")) {
        // Diagnostic: end the frame without building or submitting any ImGui draw data.
        ImGui::EndFrame();
        return;
    }

    ImGui::Render();
    ImGuiRendererRender(cmd);
}

}  // namespace eg::wicked
