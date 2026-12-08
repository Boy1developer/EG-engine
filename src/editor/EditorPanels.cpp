#include <eg/editor/EditorPanels.hpp>

#include <eg/engine/SceneSerializer.hpp>

#include <imgui.h>
#include <imgui_internal.h> // Side bars and the default dock layout.
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace eg::editor {
namespace {

// One transform row. The coloured axis buttons reset that axis to its default.
bool DrawVec3(const char* label, float values[3], const float resetValue)
{
    bool changed = false;
    ImGui::PushID(label);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableSetColumnIndex(1);
    constexpr const char* axes[] = {"X", "Y", "Z"};
    const ImVec4 colors[] = {{0.62F, 0.22F, 0.24F, 1.0F}, {0.24F, 0.50F, 0.24F, 1.0F},
                             {0.20F, 0.36F, 0.66F, 1.0F}};
    const float button = ImGui::GetFrameHeight();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float field = (std::max)((ImGui::GetContentRegionAvail().x - 2.0F * spacing) / 3.0F - button, 1.0F);
    for (int axis = 0; axis < 3; ++axis) {
        if (axis != 0)
            ImGui::SameLine();
        ImGui::PushID(axis);
        ImGui::PushStyleColor(ImGuiCol_Button, colors[axis]);
        if (ImGui::Button(axes[axis], ImVec2(button, button))) {
            values[axis] = resetValue;
            changed = true;
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0F, 0.0F);
        ImGui::SetNextItemWidth(field);
        changed |= ImGui::DragFloat("##value", &values[axis], 0.05F, 0.0F, 0.0F, "%.2f");
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

// A button that stays highlighted while its option is active.
bool ToggleButton(const char* label, const bool active, const char* tooltip)
{
    if (active)
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    const bool clicked = ImGui::Button(label);
    if (active)
        ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", tooltip);
    return clicked;
}

} // namespace

void EditorPanels::AddRawMouseDelta(const float deltaX, const float deltaY)
{
    m_rawMouseDeltaX += deltaX;
    m_rawMouseDeltaY += deltaY;
}

bool EditorPanels::IsSelected(const std::uint64_t id) const
{
    return std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), id) != m_selectedObjectIds.end();
}

void EditorPanels::SelectOnly(const std::uint64_t id)
{
    ClearSelection();
    if (id != 0) {
        m_selectedObjectId = id;
        m_selectedObjectIds = {id};
    }
}

void EditorPanels::ToggleSelection(const std::uint64_t id)
{
    if (id == 0)
        return;
    const auto it = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), id);
    if (it == m_selectedObjectIds.end()) {
        m_selectedObjectIds.push_back(id);
        m_selectedObjectId = id;
        return;
    }
    m_selectedObjectIds.erase(it);
    if (m_selectedObjectId == id)
        m_selectedObjectId = m_selectedObjectIds.empty() ? 0 : m_selectedObjectIds.back();
}

void EditorPanels::ClearSelection()
{
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
}

void EditorPanels::PruneSelection(const Scene& scene)
{
    std::erase_if(m_selectedObjectIds,
                  [&scene](const std::uint64_t id) { return scene.FindObject(id) == nullptr; });
    if (!IsSelected(m_selectedObjectId))
        m_selectedObjectId = m_selectedObjectIds.empty() ? 0 : m_selectedObjectIds.back();
}

void EditorPanels::Play(const Scene& scene)
{
    if (IsPlaying())
        return;
    m_playSnapshot = scene.Objects();
    m_physics = std::make_unique<PhysicsWorld>(scene);
    m_paused = false;
    m_gizmoBefore.clear();
    m_gizmoWasUsing = false;
    Log("Play");
}

void EditorPanels::TogglePause()
{
    if (IsPlaying())
        m_paused = !m_paused;
}

void EditorPanels::Stop(Scene& scene)
{
    if (!IsPlaying())
        return;
    m_physics.reset();
    m_paused = false;
    scene.SetObjects(std::move(m_playSnapshot));
    m_playSnapshot.clear();
    PruneSelection(scene);
    Log("Stopped");
}

// Scene edits are locked while playing; each editing entry point checks this.
void EditorPanels::AddObject(Scene& scene, const ObjectType type)
{
    if (IsPlaying())
        return;
    SelectOnly(scene.AddObject(type).id);
}

void EditorPanels::DuplicateSelection(Scene& scene)
{
    if (IsPlaying())
        return;
    // Copy by value first: AddObject can reallocate the object list.
    std::vector<SceneObject> originals;
    for (const SceneObject& object : scene.Objects())
        if (IsSelected(object.id))
            originals.push_back(object);
    if (originals.empty())
        return;

    const std::uint64_t primary = m_selectedObjectId;
    std::uint64_t primaryCopy = 0;
    std::vector<std::uint64_t> copies;
    for (const SceneObject& original : originals) {
        SceneObject& copy = scene.AddObject(original.type);
        copy.transform = original.transform;
        copy.physics = original.physics;
        copy.transform.position.x += 1.0F;
        copies.push_back(copy.id);
        if (original.id == primary)
            primaryCopy = copy.id;
    }
    m_selectedObjectIds = std::move(copies);
    m_selectedObjectId = primaryCopy != 0 ? primaryCopy : m_selectedObjectIds.back();
}

void EditorPanels::DeleteSelection(Scene& scene)
{
    if (IsPlaying())
        return;
    for (const std::uint64_t id : m_selectedObjectIds)
        scene.RemoveObject(id);
    ClearSelection();
}

void EditorPanels::Undo(Scene& scene)
{
    if (!IsPlaying() && m_history.Undo(scene))
        PruneSelection(scene);
}

void EditorPanels::Redo(Scene& scene)
{
    if (!IsPlaying() && m_history.Redo(scene))
        PruneSelection(scene);
}

void EditorPanels::ResetDocument(const Scene& scene)
{
    ClearSelection();
    m_gizmoBefore.clear();
    m_gizmoWasUsing = false;
    m_boxPending = false;
    m_history.Reset(scene);
    m_historyReady = true;
    m_savedObjects = scene.Objects();
}

bool EditorPanels::Save(Scene& scene, const bool chooseNewPath)
{
    std::filesystem::path path = m_scenePath;
    if (chooseNewPath || path.empty()) {
        if (!m_dialogs.chooseSave)
            return false;
        const auto chosen = m_dialogs.chooseSave();
        if (!chosen)
            return false;
        path = *chosen;
    }
    std::string error;
    if (!SaveScene(scene, path, error)) {
        Log("Save failed: " + error);
        return false;
    }
    m_scenePath = std::move(path);
    m_savedObjects = scene.Objects();
    Log("Scene saved");
    return true;
}

bool EditorPanels::ConfirmDiscard(Scene& scene)
{
    Stop(scene); // Never save or discard the simulated state.
    if (!HasUnsavedChanges(scene))
        return true;
    if (!m_dialogs.confirmUnsaved)
        return false;
    switch (m_dialogs.confirmUnsaved()) {
    case UnsavedChoice::Save: return Save(scene, false);
    case UnsavedChoice::Discard: return true;
    case UnsavedChoice::Cancel: break;
    }
    return false;
}

void EditorPanels::NewDefaultScene(Scene& scene)
{
    Stop(scene);
    scene = Scene{};
    SceneObject& ground = scene.AddObject(ObjectType::Cube);
    ground.name = "Ground";
    ground.transform.position.y = -0.06F; // Just below the grid to avoid flicker.
    ground.transform.scale = {10.0F, 0.1F, 10.0F};
    SceneObject& cube = scene.AddObject(ObjectType::Cube);
    cube.name = "Cube";
    cube.transform.position = {-1.0F, 2.5F, 0.0F};
    cube.transform.rotation = {20.0F, 0.0F, 15.0F};
    cube.physics.body = BodyType::Dynamic;
    SceneObject& capsule = scene.AddObject(ObjectType::Capsule);
    capsule.name = "Capsule";
    capsule.transform.position = {1.0F, 3.0F, 0.0F};
    capsule.physics.body = BodyType::Dynamic;
    m_scenePath.clear();
    ResetDocument(scene);
}

void EditorPanels::ProcessFileActions(Scene& scene)
{
    const FileAction action = m_pendingFileAction;
    m_pendingFileAction = FileAction::None;
    if (action != FileAction::None)
        Stop(scene);
    switch (action) {
    case FileAction::None:
        break;
    case FileAction::Save:
        Save(scene, false);
        break;
    case FileAction::SaveAs:
        Save(scene, true);
        break;
    case FileAction::New:
        if (ConfirmDiscard(scene)) {
            NewDefaultScene(scene);
            Log("New scene");
        }
        break;
    case FileAction::Open: {
        if (!m_dialogs.chooseOpen || !ConfirmDiscard(scene))
            break;
        const auto chosen = m_dialogs.chooseOpen();
        if (!chosen)
            break;
        std::string error;
        if (!LoadScene(scene, *chosen, error)) {
            Log("Open failed: " + error);
            break;
        }
        m_scenePath = *chosen;
        ResetDocument(scene);
        Log("Scene loaded");
        break;
    }
    }
}

void EditorPanels::Log(std::string message)
{
    m_log.push_back(std::move(message));
    if (m_log.size() > 200)
        m_log.erase(m_log.begin());
}

void EditorPanels::DrawMenuBar(Scene& scene)
{
    if (!ImGui::BeginMainMenuBar())
        return;
    if (ImGui::BeginMenu("File", !IsPlaying())) {
        if (ImGui::MenuItem("New", "Ctrl+N")) m_pendingFileAction = FileAction::New;
        if (ImGui::MenuItem("Open...", "Ctrl+O")) m_pendingFileAction = FileAction::Open;
        if (ImGui::MenuItem("Save", "Ctrl+S")) m_pendingFileAction = FileAction::Save;
        if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) m_pendingFileAction = FileAction::SaveAs;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit", !IsPlaying())) {
        const bool hasSelection = !m_selectedObjectIds.empty();
        if (ImGui::MenuItem("Undo", "Ctrl+Z")) Undo(scene);
        if (ImGui::MenuItem("Redo", "Ctrl+Y")) Redo(scene);
        ImGui::Separator();
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, hasSelection)) DuplicateSelection(scene);
        if (ImGui::MenuItem("Delete", "Del", false, hasSelection)) DeleteSelection(scene);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Add", !IsPlaying())) {
        if (ImGui::MenuItem("Cube")) AddObject(scene, ObjectType::Cube);
        if (ImGui::MenuItem("Capsule")) AddObject(scene, ObjectType::Capsule);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        if (ImGui::MenuItem("Reset Layout")) m_resetLayout = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void EditorPanels::DrawToolbar(Scene& scene)
{
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    const float height = ImGui::GetFrameHeight() + 2.0F * ImGui::GetStyle().WindowPadding.y;
    if (ImGui::BeginViewportSideBar("##Toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
        const auto tool = [this](const char* label, const GizmoMode mode, const char* tooltip) {
            if (ToggleButton(label, m_gizmoMode == mode, tooltip))
                m_gizmoMode = mode;
            ImGui::SameLine();
        };
        tool("Hand", GizmoMode::Hand, "Pan the view (Q)");
        tool("Move", GizmoMode::Translate, "Move (W)");
        tool("Rotate", GizmoMode::Rotate, "Rotate (E)");
        tool("Scale", GizmoMode::Scale, "Scale (R)");
        tool("All", GizmoMode::Universal, "Move, rotate and scale (T)");
        ImGui::SameLine(0.0F, ImGui::GetFontSize());
        if (ImGui::Button(m_localSpace ? "Local" : "Global")) m_localSpace = !m_localSpace;
        ImGui::SetItemTooltip("Gizmo axes (L)");
        ImGui::SameLine();
        if (ImGui::Button(m_useCenterPivot ? "Center" : "Pivot")) m_useCenterPivot = !m_useCenterPivot;
        ImGui::SetItemTooltip("Rotation and scale origin for several objects (U)");
        ImGui::SameLine();
        if (ToggleButton("Snap", m_snapEnabled, "Snap while transforming (or hold Ctrl)"))
            m_snapEnabled = !m_snapEnabled;
        ImGui::SameLine(0.0F, 2.0F);
        if (ImGui::ArrowButton("##SnapOptions", ImGuiDir_Down)) ImGui::OpenPopup("SnapSettingsPopup");
        if (ImGui::BeginPopup("SnapSettingsPopup")) {
            ImGui::PushItemWidth(ImGui::GetFontSize() * 7.0F);
            ImGui::DragFloat("Move step", &m_gizmoSettings.moveSnap, 0.05F, 0.01F, 100.0F);
            ImGui::DragFloat("Rotate step", &m_gizmoSettings.rotateSnapDegrees, 1.0F, 1.0F, 180.0F);
            ImGui::DragFloat("Scale step", &m_gizmoSettings.scaleSnap, 0.01F, 0.01F, 10.0F);
            ImGui::DragFloat("Gizmo size", &m_gizmoSettings.screenSize, 0.005F, 0.03F, 0.3F);
            ImGui::PopItemWidth();
            ImGui::EndPopup();
        }

        const float playWidth = ImGui::GetFontSize() * 11.0F;
        ImGui::SameLine();
        ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX() + ImGui::GetFontSize(),
                                        (ImGui::GetWindowWidth() - playWidth) * 0.5F));
        if (ToggleButton("Play", IsPlaying(), "Run physics (Ctrl+P)"))
            Play(scene);
        ImGui::SameLine();
        ImGui::BeginDisabled(!IsPlaying());
        if (ToggleButton("Pause", m_paused, "Pause the simulation"))
            TogglePause();
        ImGui::SameLine();
        if (ImGui::Button("Stop"))
            Stop(scene);
        ImGui::SetItemTooltip("Restore the scene (Ctrl+P)");
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void EditorPanels::DrawStatusBar(const Scene& scene)
{
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    const float height = ImGui::GetTextLineHeight() + 2.0F * ImGui::GetStyle().WindowPadding.y;
    if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
        if (IsPlaying()) {
            ImGui::TextColored({1.0F, 0.72F, 0.25F, 1.0F}, "%s", m_paused ? "PAUSED" : "PLAYING");
            ImGui::SameLine();
        }
        ImGui::Text("Objects: %zu   Selected: %zu", scene.Objects().size(), m_selectedObjectIds.size());
        ImGui::SameLine(0.0F, ImGui::GetFontSize() * 2.0F);
        ImGui::TextDisabled("Right mouse + WASD: fly    Middle: pan    Alt + Left: orbit    F: focus");
    }
    ImGui::End();
}

void EditorPanels::DrawDockSpace()
{
    const ImGuiID dockspace = ImGui::GetID("EGEngineDockSpace");
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    // Build the default layout on first run; afterwards ImGui remembers the user's own.
    if (m_resetLayout || ImGui::DockBuilderGetNode(dockspace) == nullptr) {
        m_resetLayout = false;
        ImGui::DockBuilderRemoveNode(dockspace);
        ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace, viewport->WorkSize);
        ImGuiID center = dockspace;
        const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.18F, nullptr, &center);
        const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28F, nullptr, &center);
        const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.24F, nullptr, &center);
        ImGui::DockBuilderDockWindow("Hierarchy", left);
        ImGui::DockBuilderDockWindow("Inspector", right);
        ImGui::DockBuilderDockWindow("Console", bottom);
        ImGui::DockBuilderDockWindow("Scene", center);
        ImGui::DockBuilderDockWindow("Event Sheet", center);
        ImGui::DockBuilderFinish(dockspace);
        m_focusSceneFrames = 3; // Show the Scene tab, not Event Sheet, once docked.
    }
    ImGui::DockSpaceOverViewport(dockspace, viewport);
}

void EditorPanels::DrawEventSheet()
{
    if (ImGui::Begin("Event Sheet"))
        ImGui::TextDisabled("Event Sheets are not available yet.");
    ImGui::End();
}

void EditorPanels::DrawConsole()
{
    if (ImGui::Begin("Console")) {
        if (ImGui::SmallButton("Clear"))
            m_log.clear();
        ImGui::Separator();
        ImGui::BeginChild("Messages");
        for (const std::string& message : m_log)
            ImGui::TextUnformatted(message.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
            ImGui::SetScrollHereY(1.0F);
        ImGui::EndChild();
    }
    ImGui::End();
}

void EditorPanels::HandleShortcuts(Scene& scene)
{
    const ImGuiIO& io = ImGui::GetIO();
    // Not while typing, dragging a value or gizmo, or flying (Ctrl+D would move and duplicate).
    if (io.WantTextInput || ImGui::IsAnyItemActive() || m_gizmoWasUsing || m_camera.IsFlying() ||
        ImGui::IsMouseDown(ImGuiMouseButton_Right))
        return;
    const bool command = io.KeyCtrl || io.KeySuper;
    const auto pressed = [](const ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    if (command && pressed(ImGuiKey_P)) {
        if (IsPlaying()) Stop(scene); else Play(scene);
        return;
    }
    if (command && !IsPlaying()) {
        if (pressed(ImGuiKey_Z)) { if (io.KeyShift) Redo(scene); else Undo(scene); }
        if (pressed(ImGuiKey_Y)) Redo(scene);
        if (pressed(ImGuiKey_D)) DuplicateSelection(scene);
        if (pressed(ImGuiKey_N)) m_pendingFileAction = FileAction::New;
        if (pressed(ImGuiKey_O)) m_pendingFileAction = FileAction::Open;
        if (pressed(ImGuiKey_S)) m_pendingFileAction = io.KeyShift ? FileAction::SaveAs : FileAction::Save;
    }
    if (pressed(ImGuiKey_Delete))
        DeleteSelection(scene);
}

void EditorPanels::Draw(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context)
{
    if (!m_historyReady) {
        m_history.Reset(scene);
        m_historyReady = true;
    }
    ImGuizmo::BeginFrame();
    DrawMenuBar(scene);
    DrawToolbar(scene);
    DrawStatusBar(scene);
    DrawDockSpace();
    HandleShortcuts(scene);
    if (IsPlaying() && !m_paused)
        m_physics->Advance(scene, ImGui::GetIO().DeltaTime);
    DrawHierarchy(scene);
    DrawViewport(scene, viewport, context);
    DrawEventSheet();
    DrawInspector(scene);
    DrawConsole();

    // Record one undo step once an interaction (drag, typing, gizmo) has finished.
    if (!IsPlaying() && !ImGui::IsAnyItemActive() && !m_gizmoWasUsing)
        m_history.Commit(scene);
}

void EditorPanels::DrawHierarchy(Scene& scene)
{
    if (!ImGui::Begin("Hierarchy")) {
        ImGui::End();
        return;
    }
    ImGui::BeginDisabled(IsPlaying());
    if (ImGui::Button("+ Add"))
        ImGui::OpenPopup("ObjectListContext");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputTextWithHint("##Filter", "Search", m_filter, sizeof(m_filter));
    ImGui::Separator();
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() &&
        ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        ImGui::OpenPopup("ObjectListContext");
    if (ImGui::BeginPopup("ObjectListContext")) {
        if (ImGui::MenuItem("Cube"))
            AddObject(scene, ObjectType::Cube);
        if (ImGui::MenuItem("Capsule"))
            AddObject(scene, ObjectType::Capsule);
        ImGui::EndPopup();
    }
    if (scene.Objects().empty())
        ImGui::TextDisabled("The scene is empty.");

    const auto lower = [](std::string text) {
        for (char& character : text)
            character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        return text;
    };
    const std::string filter = lower(m_filter);
    for (const auto& object : scene.Objects()) {
        if (!filter.empty() && lower(object.name).find(filter) == std::string::npos)
            continue;
        const bool selected = IsSelected(object.id);
        ImGui::PushID(static_cast<int>(object.id & 0x7fffffff));
        const std::string label = (object.name.empty() ? std::string("(unnamed)") : object.name) + "###row";
        if (ImGui::Selectable(label.c_str(), selected)) {
            if (ImGui::GetIO().KeyCtrl) {
                ToggleSelection(object.id);
            } else if (ImGui::GetIO().KeyShift && m_selectedObjectId != 0) {
                auto first = std::find_if(scene.Objects().begin(), scene.Objects().end(),
                    [this](const SceneObject& entry) { return entry.id == m_selectedObjectId; });
                auto last = std::find_if(scene.Objects().begin(), scene.Objects().end(),
                    [&object](const SceneObject& entry) { return entry.id == object.id; });
                if (first != scene.Objects().end() && last != scene.Objects().end()) {
                    if (first > last) std::swap(first, last);
                    m_selectedObjectIds.clear();
                    for (auto it = first; it <= last; ++it) m_selectedObjectIds.push_back(it->id);
                }
            } else {
                SelectOnly(object.id);
            }
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            const Vec3 center = object.transform.position;
            const float radius = 0.5F * (std::max)({std::abs(object.transform.scale.x),
                std::abs(object.transform.scale.y), std::abs(object.transform.scale.z)});
            m_camera.Focus(center, radius);
        }
        ImGui::PopID();
    }
    ImGui::End();
}

void EditorPanels::DrawViewport(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context)
{
    if (m_focusSceneFrames > 0) {
        --m_focusSceneFrames;
        ImGui::SetNextWindowFocus();
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    const bool visible = ImGui::Begin("Scene", nullptr,
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (!visible) {
        // Release any camera or selection drag while the tab is hidden.
        m_camera.Update(CameraInput{});
        m_boxPending = false;
        m_gizmoWasUsing = false;
        m_rawMouseDeltaX = m_rawMouseDeltaY = 0.0F;
        ImGui::End();
        return;
    }
    ImGui::SetCursorPos({ImGui::GetCursorPosX() + 6.0F, ImGui::GetCursorPosY() + 4.0F});
    if (ImGui::Button(m_camera.Projection() == CameraProjection::Perspective ? "Perspective" : "Orthographic"))
        m_camera.ToggleProjection();
    ImGui::SetItemTooltip("Switch projection (P)");
    ImGui::SameLine();
    if (ImGui::Button("Camera")) ImGui::OpenPopup("CameraSettingsPopup");
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0F, 8.0F));
    if (ImGui::BeginPopup("CameraSettingsPopup")) {
        CameraSettings& settings = m_camera.Settings();
        ImGui::DragFloat("Speed", &settings.moveSpeed, 0.1F, 0.1F, 500.0F);
        ImGui::DragFloat("Acceleration", &settings.acceleration, 0.1F, 0.1F, 100.0F);
        ImGui::Checkbox("Smoothing", &settings.smoothing);
        ImGui::DragFloat("Field of view", &settings.fieldOfViewDegrees, 0.5F, 10.0F, 120.0F);
        ImGui::DragFloat("Near clip", &settings.nearClip, 0.01F, 0.01F, 10.0F);
        ImGui::DragFloat("Far clip", &settings.farClip, 1.0F, 10.0F, 10000.0F);
        settings.nearClip = (std::max)(settings.nearClip, 0.01F);
        settings.farClip = (std::max)(settings.farClip, settings.nearClip + 0.01F);
        ImGui::DragFloat("Orthographic size", &settings.orthographicSize, 0.1F, 0.05F, 10000.0F);
        ImGui::Checkbox("Invert Y", &settings.invertY);
        ImGui::DragFloat("Orbit sensitivity", &settings.orbitSensitivity, 0.001F, 0.001F, 0.1F);
        ImGui::DragFloat("Pan sensitivity", &settings.panSensitivity, 0.01F, 0.01F, 10.0F);
        if (ImGui::Button("Reset Camera")) m_camera.Reset();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();

    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x > 1.0F && size.y > 1.0F) {
        const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();
        const ImVec2 viewportBottomRight(viewportPosition.x + size.x, viewportPosition.y + size.y);
        const bool viewportHovered = ImGui::IsWindowHovered() &&
            ImGui::IsMouseHoveringRect(viewportPosition, viewportBottomRight) &&
            !ImGui::IsAnyItemActive();
        ImGuiIO& io = ImGui::GetIO();
        const bool cameraInputAllowed = !io.WantTextInput;
        const float deltaTime = (std::min)(io.DeltaTime, 0.1F);

        CameraInput input{};
        input.deltaTime = deltaTime;
        input.viewportHeight = size.y;
        input.viewportHovered = viewportHovered;
        input.rightPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.leftPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.middlePressed = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.alt = io.KeyAlt;
        input.control = io.KeyCtrl;
        input.shift = io.KeyShift;
        input.gizmoOver = ImGuizmo::IsOver();
        input.gizmoUsing = ImGuizmo::IsUsing();
        input.handTool = m_gizmoMode == GizmoMode::Hand;
        input.scroll = (viewportHovered || m_camera.IsFlying()) ? io.MouseWheel : 0.0F;
        input.mouseDeltaX = m_camera.IsFlying() ? m_rawMouseDeltaX : io.MouseDelta.x;
        input.mouseDeltaY = m_camera.IsFlying() ? m_rawMouseDeltaY : io.MouseDelta.y;
        if (cameraInputAllowed) {
            if (viewportHovered && ImGui::IsKeyPressed(ImGuiKey_F) && m_selectedObjectId != 0) {
                if (const SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
                    const float radius = 0.5F * (std::max)({std::abs(selected->transform.scale.x),
                        std::abs(selected->transform.scale.y), std::abs(selected->transform.scale.z)});
                    m_camera.Focus(selected->transform.position, radius);
                }
            }
            if (viewportHovered && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P))
                m_camera.ToggleProjection();
            input.moveForward = ImGui::IsKeyDown(ImGuiKey_W);
            input.moveBackward = ImGui::IsKeyDown(ImGuiKey_S);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A);
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_Q);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_E);
        }
        m_camera.Update(input);
        m_rawMouseDeltaX = 0.0F;
        m_rawMouseDeltaY = 0.0F;

        viewport.Render(context, scene, static_cast<int>(size.x), static_cast<int>(size.y), m_camera,
                        m_selectedObjectIds);
        ImGui::Image(reinterpret_cast<ImTextureID>(viewport.Texture()), size);
        const bool viewportImageHovered = ImGui::IsItemHovered();
        const bool selectClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        viewport.DrawViewGizmo(m_camera, viewportPosition.x, viewportPosition.y, size.x, size.y);
        const bool viewGizmoHovered = viewport.IsViewGizmoHovered();
        if (cameraInputAllowed && viewportHovered && !m_camera.IsFlying()) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_Q)) m_gizmoMode = GizmoMode::Hand;
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoMode = GizmoMode::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoMode = GizmoMode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R)) m_gizmoMode = GizmoMode::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_T)) m_gizmoMode = GizmoMode::Universal;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_L)) m_localSpace = !m_localSpace;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_U)) m_useCenterPivot = !m_useCenterPivot;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            if (m_gizmoMode != GizmoMode::Hand && !IsPlaying()) {
                int operation = ImGuizmo::TRANSLATE;
                if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
                if (m_gizmoMode == GizmoMode::Scale) operation = ImGuizmo::SCALE;
                if (m_gizmoMode == GizmoMode::Universal) operation = ImGuizmo::UNIVERSAL;
                ImGuizmo::SetGizmoSizeClipSpace(m_gizmoSettings.screenSize);
                const bool usingGizmo = ImGuizmo::IsUsing();
                const bool startingGizmo = ImGuizmo::IsOver() && io.MouseClicked[ImGuiMouseButton_Left];
                if ((startingGizmo || usingGizmo) && !m_gizmoWasUsing) {
                    m_gizmoBefore.clear();
                    const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                        ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                    for (const std::uint64_t id : ids) {
                        if (const SceneObject* item = scene.FindObject(id))
                            m_gizmoBefore.push_back({id, item->transform});
                    }
                }
                const bool transformChanged = viewport.Manipulate(*selected, viewportPosition.x,
                    viewportPosition.y, size.x, size.y, operation, m_localSpace,
                    m_snapEnabled || io.KeyCtrl, m_gizmoSettings.moveSnap,
                    m_gizmoSettings.rotateSnapDegrees, m_gizmoSettings.scaleSnap);
                const bool gizmoStillUsing = ImGuizmo::IsUsing();
                if (gizmoStillUsing || transformChanged) {
                    const Transform primaryBefore = [&]() {
                        for (const TransformState& state : m_gizmoBefore)
                            if (state.objectId == selected->id) return state.transform;
                        return selected->transform;
                    }();
                    Vec3 groupPivot = primaryBefore.position;
                    if (m_useCenterPivot && !m_gizmoBefore.empty()) {
                        groupPivot = {};
                        for (const TransformState& state : m_gizmoBefore) {
                            groupPivot.x += state.transform.position.x;
                            groupPivot.y += state.transform.position.y;
                            groupPivot.z += state.transform.position.z;
                        }
                        const float count = static_cast<float>(m_gizmoBefore.size());
                        groupPivot.x /= count;
                        groupPivot.y /= count;
                        groupPivot.z /= count;
                    }
                    for (const std::uint64_t id : m_selectedObjectIds) {
                        if (id == selected->id) continue;
                        const auto before = std::find_if(m_gizmoBefore.begin(), m_gizmoBefore.end(),
                            [id](const TransformState& state) { return state.objectId == id; });
                        if (before != m_gizmoBefore.end()) {
                            if (SceneObject* item = scene.FindObject(id))
                                viewport.ApplySelectionTransform(*item, *selected, primaryBefore,
                                                                 before->transform, groupPivot);
                        }
                    }
                }
                m_gizmoWasUsing = gizmoStillUsing;
            }
        }
        if (!scene.FindObject(m_selectedObjectId) || m_gizmoMode == GizmoMode::Hand || IsPlaying())
            m_gizmoWasUsing = false;
        // Left button: a click picks one object, a drag selects everything inside the box.
        if (selectClick && viewportImageHovered && !viewGizmoHovered && !input.handTool &&
            !input.alt && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            m_boxPending = true;
            m_boxStartX = io.MousePos.x;
            m_boxStartY = io.MousePos.y;
        }
        if (m_boxPending) {
            const float endX = std::clamp(io.MousePos.x, viewportPosition.x, viewportBottomRight.x);
            const float endY = std::clamp(io.MousePos.y, viewportPosition.y, viewportBottomRight.y);
            const bool dragged = std::abs(endX - m_boxStartX) > 4.0F || std::abs(endY - m_boxStartY) > 4.0F;
            const bool additive = io.KeyCtrl || io.KeyShift;
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (dragged) {
                    const ImVec2 from((std::min)(m_boxStartX, endX), (std::min)(m_boxStartY, endY));
                    const ImVec2 to((std::max)(m_boxStartX, endX), (std::max)(m_boxStartY, endY));
                    ImDrawList* drawList = ImGui::GetWindowDrawList();
                    drawList->AddRectFilled(from, to, IM_COL32(80, 150, 235, 40));
                    drawList->AddRect(from, to, IM_COL32(110, 175, 255, 220));
                }
            } else {
                m_boxPending = false;
                if (dragged) {
                    if (!additive)
                        ClearSelection();
                    for (const std::uint64_t id : viewport.PickRect(scene, m_boxStartX, m_boxStartY,
                             endX, endY, viewportPosition.x, viewportPosition.y, size.x, size.y))
                        if (!IsSelected(id))
                            ToggleSelection(id);
                } else {
                    const std::uint64_t hit = viewport.Pick(scene, endX, endY, viewportPosition.x,
                                                            viewportPosition.y, size.x, size.y);
                    if (additive)
                        ToggleSelection(hit);
                    else
                        SelectOnly(hit);
                }
            }
        }

        if (m_camera.SpeedOverlayVisible()) {
            const ImVec2 overlayPosition(viewportPosition.x + 12.0F, viewportPosition.y + 12.0F);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(overlayPosition, ImVec2(overlayPosition.x + 138.0F,
                                     overlayPosition.y + 28.0F), IM_COL32(20, 24, 30, 210), 5.0F);
            char speedText[48]{};
            std::snprintf(speedText, sizeof(speedText), "Speed: %.1f", m_camera.Speed());
            drawList->AddText(ImVec2(overlayPosition.x + 8.0F, overlayPosition.y + 6.0F),
                              IM_COL32(240, 244, 248, 255), speedText);
        }
    }
    ImGui::End();
}

void EditorPanels::DrawInspector(Scene& scene)
{
    if (!ImGui::Begin("Inspector")) {
        ImGui::End();
        return;
    }
    SceneObject* object = scene.FindObject(m_selectedObjectId);
    if (object == nullptr) {
        ImGui::TextDisabled("Select an object to edit its properties.");
        ImGui::End();
        return;
    }

    ImGui::BeginDisabled(IsPlaying());
    // Widget state must not carry over from one object to another.
    ImGui::PushID(static_cast<int>(object->id & 0x7fffffff));
    char name[256]{};
    const auto nameLength = object->name.size() < sizeof(name) - 1 ? object->name.size() : sizeof(name) - 1;
    object->name.copy(name, nameLength);
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputTextWithHint("##Name", "Name", name, sizeof(name)))
        object->name = name;
    ImGui::TextDisabled("%s", object->type == ObjectType::Cube ? "Cube" : "Capsule");
    if (m_selectedObjectIds.size() > 1)
        ImGui::TextDisabled("%zu selected; editing the active one.", m_selectedObjectIds.size());

    // Each component gets its own collapsible section.
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen) &&
        ImGui::BeginTable("TransformFields", 2)) {
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 4.5F);
        ImGui::TableSetupColumn("Values", ImGuiTableColumnFlags_WidthStretch);
        float position[] = {object->transform.position.x, object->transform.position.y,
                            object->transform.position.z};
        if (DrawVec3("Position", position, 0.0F))
            object->transform.position = {position[0], position[1], position[2]};

        float rotation[] = {object->transform.rotation.x, object->transform.rotation.y,
                            object->transform.rotation.z};
        if (DrawVec3("Rotation", rotation, 0.0F))
            object->transform.rotation = {rotation[0], rotation[1], rotation[2]};

        float scale[] = {object->transform.scale.x, object->transform.scale.y,
                         object->transform.scale.z};
        if (DrawVec3("Scale", scale, 1.0F))
            object->transform.scale = {scale[0], scale[1], scale[2]};
        ImGui::EndTable();
    }
    if (ImGui::CollapsingHeader("Physics", ImGuiTreeNodeFlags_DefaultOpen)) {
        PhysicsProperties& physics = object->physics;
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6F);
        int body = static_cast<int>(physics.body);
        if (ImGui::Combo("Body", &body, "None\0Static\0Dynamic\0"))
            physics.body = static_cast<BodyType>(body);
        if (physics.body == BodyType::Dynamic)
            ImGui::DragFloat("Mass (kg)", &physics.mass, 0.1F, 0.001F, 100000.0F, "%.3f",
                             ImGuiSliderFlags_AlwaysClamp);
        if (physics.body != BodyType::None) {
            ImGui::SliderFloat("Friction", &physics.friction, 0.0F, 1.0F, "%.2f",
                               ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Bounce", &physics.restitution, 0.0F, 1.0F, "%.2f",
                               ImGuiSliderFlags_AlwaysClamp);
        }
        ImGui::PopItemWidth();
    }
    ImGui::PopID();
    ImGui::EndDisabled();
    ImGui::End();
}

} // namespace eg::editor
