#include <eg/editor/EditorPanels.hpp>

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cmath>

namespace eg::editor {
namespace {

bool DrawVec3(const char* label, float values[3])
{
    bool changed = false;
    ImGui::PushID(label);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(label);
    ImGui::TableSetColumnIndex(1);
    constexpr const char* axes[] = {"X", "Y", "Z"};
    const float itemWidth = (ImGui::GetContentRegionAvail().x - 8.0F) / 3.0F;
    for (int axis = 0; axis < 3; ++axis) {
        if (axis != 0)
            ImGui::SameLine(0.0F, 4.0F);
        ImGui::PushID(axis);
        ImGui::SetNextItemWidth(itemWidth);
        changed |= ImGui::DragFloat(axes[axis], &values[axis], 0.1F, 0.0F, 0.0F, "%.2f");
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

} // namespace

void EditorPanels::Draw(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context)
{
    ImGuizmo::BeginFrame();
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(mainViewport->WorkPos);
    ImGui::SetNextWindowSize(mainViewport->WorkSize);
    ImGui::SetNextWindowViewport(mainViewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    constexpr ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("EGEngineRoot", nullptr, rootFlags);

    if (ImGui::BeginTable("EditorLayout", 3,
                          ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                              ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Objects", ImGuiTableColumnFlags_WidthFixed, 230.0F);
        ImGui::TableSetupColumn("Scene", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Properties", ImGuiTableColumnFlags_WidthFixed, 300.0F);
        ImGui::TableNextColumn();
        DrawObjectList(scene);
        ImGui::TableNextColumn();
        DrawViewport(scene, viewport, context);
        ImGui::TableNextColumn();
        DrawProperties(scene);
        ImGui::EndTable();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void EditorPanels::DrawObjectList(Scene& scene)
{
    ImGui::BeginChild("ObjectsPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);

    ImGui::TextUnformatted("Objects");
    ImGui::Separator();
    if (ImGui::BeginPopupContextWindow("ObjectListContext", ImGuiPopupFlags_MouseButtonRight)) {
        if (ImGui::BeginMenu("Add Object")) {
            if (ImGui::MenuItem("Cube"))
                m_selectedObjectId = scene.AddObject(ObjectType::Cube).id;
            if (ImGui::MenuItem("Capsule"))
                m_selectedObjectId = scene.AddObject(ObjectType::Capsule).id;
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }

    ImGui::TextDisabled("Right-click to add an object");
    ImGui::Separator();
    for (const auto& object : scene.Objects()) {
        const bool selected = object.id == m_selectedObjectId;
        ImGui::PushID(static_cast<int>(object.id & 0x7fffffff));
        if (ImGui::Selectable(object.name.c_str(), selected))
            m_selectedObjectId = object.id;
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void EditorPanels::DrawViewport(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context)
{
    ImGui::TextUnformatted("Scene");
    if (ImGui::RadioButton("Move", m_gizmoMode == GizmoMode::Translate)) m_gizmoMode = GizmoMode::Translate;
    ImGui::SameLine();
    if (ImGui::RadioButton("Rotate", m_gizmoMode == GizmoMode::Rotate)) m_gizmoMode = GizmoMode::Rotate;
    ImGui::SameLine();
    if (ImGui::RadioButton("Scale", m_gizmoMode == GizmoMode::Scale)) m_gizmoMode = GizmoMode::Scale;
    ImGui::SameLine();
    ImGui::TextDisabled("Hold right mouse + WASD to fly");
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x > 1.0F && size.y > 1.0F) {
        const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();
        const ImVec2 viewportBottomRight(viewportPosition.x + size.x, viewportPosition.y + size.y);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
            ImGui::IsMouseHoveringRect(viewportPosition, viewportBottomRight)) {
            m_cameraLooking = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) m_cameraLooking = false;
        ImGuiIO& io = ImGui::GetIO();
        const float deltaTime = (std::min)(io.DeltaTime, 0.05F);
        const float cosPitch = std::cos(m_cameraPitch);
        const Vec3 forward{std::sin(m_cameraYaw) * cosPitch, std::sin(m_cameraPitch),
                           -std::cos(m_cameraYaw) * cosPitch};
        const Vec3 right{std::cos(m_cameraYaw), 0.0F, std::sin(m_cameraYaw)};
        if (m_cameraLooking) {
            m_cameraYaw += io.MouseDelta.x * 0.003F;
            m_cameraPitch = std::clamp(m_cameraPitch - io.MouseDelta.y * 0.003F, -1.5F, 1.5F);
            const float step = 5.0F * deltaTime;
            if (ImGui::IsKeyDown(ImGuiKey_W)) { m_cameraPosition.x += forward.x*step; m_cameraPosition.y += forward.y*step; m_cameraPosition.z += forward.z*step; }
            if (ImGui::IsKeyDown(ImGuiKey_S)) { m_cameraPosition.x -= forward.x*step; m_cameraPosition.y -= forward.y*step; m_cameraPosition.z -= forward.z*step; }
            if (ImGui::IsKeyDown(ImGuiKey_D)) { m_cameraPosition.x += right.x*step; m_cameraPosition.z += right.z*step; }
            if (ImGui::IsKeyDown(ImGuiKey_A)) { m_cameraPosition.x -= right.x*step; m_cameraPosition.z -= right.z*step; }
            if (ImGui::IsKeyDown(ImGuiKey_E)) m_cameraPosition.y += step;
            if (ImGui::IsKeyDown(ImGuiKey_Q)) m_cameraPosition.y -= step;
        }
        viewport.Render(context, scene, static_cast<int>(size.x), static_cast<int>(size.y),
                        m_cameraPosition, m_cameraYaw, m_cameraPitch);
        ImGui::Image(reinterpret_cast<ImTextureID>(viewport.Texture()), size);
        const bool viewportHovered = ImGui::IsItemHovered();
        const bool selectClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        if (viewportHovered && io.MouseWheel != 0.0F) {
            const float zoom = io.MouseWheel * 0.8F;
            m_cameraPosition.x += forward.x*zoom; m_cameraPosition.y += forward.y*zoom; m_cameraPosition.z += forward.z*zoom;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            int operation = ImGuizmo::TRANSLATE;
            if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
            if (m_gizmoMode == GizmoMode::Scale) operation = ImGuizmo::SCALE;
            viewport.Manipulate(*selected, viewportPosition.x, viewportPosition.y, size.x, size.y, operation);
        }
        if (selectClick && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            const ImVec2 mouse = io.MousePos;
            m_selectedObjectId = viewport.Pick(scene, mouse.x, mouse.y, viewportPosition.x,
                                               viewportPosition.y, size.x, size.y);
        }
    }
}

void EditorPanels::DrawProperties(Scene& scene)
{
    ImGui::BeginChild("PropertiesPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);

    SceneObject* object = scene.FindObject(m_selectedObjectId);
    if (object == nullptr) {
        ImGui::TextUnformatted("Properties");
        ImGui::Separator();
        ImGui::TextDisabled("Select an object to edit its properties.");
        ImGui::EndChild();
        return;
    }

    ImGui::TextUnformatted("Properties");
    ImGui::Separator();
    char name[256]{};
    const auto nameLength = object->name.size() < sizeof(name) - 1 ? object->name.size() : sizeof(name) - 1;
    object->name.copy(name, nameLength);
    if (ImGui::InputText("Name", name, sizeof(name)))
        object->name = name;

    ImGui::SeparatorText("Transform");
    if (ImGui::BeginTable("TransformFields", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 72.0F);
        ImGui::TableSetupColumn("Values");
        float position[] = {object->transform.position.x, object->transform.position.y,
                            object->transform.position.z};
        if (DrawVec3("Position", position))
            object->transform.position = {position[0], position[1], position[2]};

        float rotation[] = {object->transform.rotation.x, object->transform.rotation.y,
                            object->transform.rotation.z};
        if (DrawVec3("Rotation", rotation))
            object->transform.rotation = {rotation[0], rotation[1], rotation[2]};

        float scale[] = {object->transform.scale.x, object->transform.scale.y,
                         object->transform.scale.z};
        if (DrawVec3("Size", scale))
            object->transform.scale = {scale[0], scale[1], scale[2]};
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

} // namespace eg::editor
