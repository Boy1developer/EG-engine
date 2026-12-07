#include <eg/editor/EditorPanels.hpp>

#include <imgui.h>

#include <algorithm>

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
    ImGui::SetNextWindowSize(ImVec2(1200.0F, 760.0F), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("EG Engine Editor")) {
        ImGui::End();
        return;
    }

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
    ImGui::BeginChild("SceneViewport", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Scene");
    ImGui::Separator();
    ImGui::TextDisabled("Right-drag: orbit   |   Mouse wheel: zoom");
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x > 1.0F && size.y > 1.0F) {
        if (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            const ImVec2 delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Right);
            m_cameraYaw += delta.x * 0.008F;
            m_cameraPitch = std::clamp(m_cameraPitch - delta.y * 0.008F, -1.35F, 1.35F);
            ImGui::ResetMouseDragDelta(ImGuiMouseButton_Right);
        }
        if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0F)
            m_cameraDistance = std::clamp(m_cameraDistance * (1.0F - ImGui::GetIO().MouseWheel * 0.12F), 1.5F, 40.0F);
        viewport.Render(context, scene, static_cast<int>(size.x), static_cast<int>(size.y),
                        m_cameraYaw, m_cameraPitch, m_cameraDistance);
        ImGui::Image(reinterpret_cast<ImTextureID>(viewport.Texture()), size);
    }
    ImGui::EndChild();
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
