#ifndef EG_ENGINE_BUILD_COMMIT
#define EG_ENGINE_BUILD_COMMIT "unknown"
#endif

#include <eg/editor/EditorPanels.hpp>
#include "EditorPanelsInternal.hpp"
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/AssetCopy.hpp>
#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/Recovery.hpp>
#include <eg/engine/SceneReferences.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace eg::editor {

using detail::CaptureSceneSnapshot;
using detail::NumericFloat;
using detail::PathToUtf8;
using detail::RecentProjectsStoragePath;
using detail::ToolbarFlow;
using detail::UserConfigDirectory;
using detail::Utf8Path;

namespace {

constexpr FileDialogFilter kModelFilters[] = {
    {L"FBX Models", L"*.fbx"}, {L"All Files", L"*.*"}};
constexpr FileDialogFilter kMaterialFilters[] = {
    {L"EG Engine Materials", L"*.egmat"},
    {L"Images", L"*.png;*.jpg;*.jpeg;*.tga"},
    {L"All Files", L"*.*"}};
constexpr FileDialogFilter kTextureFilters[] = {
    {L"Images", L"*.png;*.jpg;*.jpeg;*.tga"}, {L"All Files", L"*.*"}};
constexpr FileDialogFilter kProjectFilters[] = {{L"EG Engine Projects", L"*.egproj"}};

// Adapters for the event runtime: model bounds come from the editor cache and
// runtime diagnostics go to the Console panel.
bool RuntimeModelBounds(void* context, const SceneObject& object, Vec3& minimum, Vec3& maximum)
{
    return static_cast<const ModelCache*>(context)->BoundsFor(object, minimum, maximum);
}

const CollisionMesh* RuntimeCollisionMesh(void* context, const SceneObject& object)
{
    return static_cast<ModelCache*>(context)->CollisionFor(object);
}

void RuntimeLogSink(void* context, const EventLogEntry& entry)
{
    auto& messages = *static_cast<std::deque<std::string>*>(context);
    if (entry.kind == EventLogKind::DroppedRow) {
        messages.push_back("Event row " + std::to_string(entry.rowId) +
                           " not run (invalid expression)");
        return;
    }
    const char* reason = "unsupported write";
    switch (entry.kind) {
    case EventLogKind::DivideByZero: reason = "divide by zero"; break;
    case EventLogKind::NonFiniteResult: reason = "invalid math result"; break;
    case EventLogKind::UnsupportedWrite: reason = "unsupported write"; break;
    case EventLogKind::InvalidCondition: reason = "invalid condition value"; break;
    case EventLogKind::InvalidWrite: reason = "invalid size or scale"; break;
    case EventLogKind::OutOfRange: reason = "value out of range"; break;
    case EventLogKind::DroppedRow: break; // handled above
    default: break;
    }
    messages.push_back("Event row " + std::to_string(entry.rowId) + " skipped (" + reason + ")");
}

// Whether directional light objects appear in the Objects list. Flip to
// hide their rows (lights stay editable from the Add Light window and the
// viewport icon either way).
constexpr bool kShowDirectionalLightsInObjectList = true;

bool IsTextureSlot(const FileDialogPurpose purpose)
{
    if (purpose == FileDialogPurpose::EventTexturePath)
        return true;
    return purpose >= FileDialogPurpose::ReplaceAlbedoMap &&
           purpose <= FileDialogPurpose::ReplaceClearCoatRoughnessMap;
}

// Stored form for a user-picked file inside the project: project-relative
// when the pick lives under the project root, otherwise absolute.
std::string StoredPathForPickedFile(const std::filesystem::path& picked,
                                    const eg::Project& project)
{
    if (const auto relative = eg::MakeProjectRelativePath(project.rootPath, picked))
        return *relative;
    return PathToUtf8(picked);
}

// Copies an image picked outside the project into assets/textures and returns
// its project-relative path, so event texture rows stay portable.
bool CopyTextureIntoProject(const std::filesystem::path& source,
                            const eg::Project& project, std::string& storedPath)
{
    const std::filesystem::path texturesDir = project.rootPath / "assets" / "textures";
    const auto destination = eg::CopyAssetKeepExisting(source, texturesDir, nullptr);
    if (!destination)
        return false;
    storedPath = PathToUtf8(std::filesystem::path("assets") / "textures" /
                            destination->filename());
    return true;
}

std::filesystem::path RecentScenesStoragePath()
{
    const std::filesystem::path directory = UserConfigDirectory();
    if (directory.empty())
        return {};
    return directory / "recent-scenes.txt";
}

float DrawSplitter(const char* id, const ImVec2 size, const bool vertical)
{
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (hovered || active)
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    const ImU32 color = active ? IM_COL32(70, 145, 230, 210)
        : hovered ? IM_COL32(90, 120, 160, 180) : IM_COL32(55, 62, 74, 150);
    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(),
                                               ImGui::GetItemRectMax(), color);
    if (!active)
        return 0.0F;
    const ImGuiIO& io = ImGui::GetIO();
    return vertical ? io.MouseDelta.x : io.MouseDelta.y;
}

bool DrawVec3(const char* label, float values[3], bool& activated, bool& committed)
{
    bool changed = false;
    ImGui::PushID(label);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(label);
    ImGui::TableSetColumnIndex(1);
    constexpr const char* axes[] = {"X", "Y", "Z"};
    constexpr ImVec4 axisColors[] = {{0.9F, 0.3F, 0.3F, 1.0F},
                                     {0.35F, 0.8F, 0.4F, 1.0F},
                                     {0.35F, 0.55F, 1.0F, 1.0F}};
    const float axisLabelWidth = ImGui::CalcTextSize("X").x;
    const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
    const float itemWidth =
        (std::max)((ImGui::GetContentRegionAvail().x - 3.0F * axisLabelWidth -
                    5.0F * itemSpacing) /
                       3.0F,
                   10.0F);
    for (int axis = 0; axis < 3; ++axis) {
        if (axis != 0)
            ImGui::SameLine(0.0F, itemSpacing);
        ImGui::PushID(axis);
        // Colored axis letter before a plain numeric field
        // (hidden label, no steppers crowding the narrow panel).
        ImGui::PushStyleColor(ImGuiCol_Text, axisColors[axis]);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(axes[axis]);
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0F, 2.0F);
        ImGui::SetNextItemWidth(itemWidth);
        changed |= ImGui::InputFloat("##axis", &values[axis], 0.0F, 0.0F, "%.2f");
        activated |= ImGui::IsItemActivated();
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

} // namespace

void EditorPanels::QueueFileDialog(const FileDialogPurpose purpose)
{
    m_pendingFileDialogs.push_back(purpose);
}

void EditorPanels::ProcessPendingActions(const std::uintptr_t ownerWindow, Scene& scene,
                                         eg::render::IRenderer& renderer)
{
    m_ownerWindow = ownerWindow;
    ProcessOnePendingAction(ownerWindow);
    if (m_projectDialogResult.has_value() || !m_fileDialogResults.empty())
        m_dirtyCacheValid = false;
    ApplyMaterialDialogResults(scene);
    // An image picked for the event picker goes to the next Events draw.
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose == FileDialogPurpose::EventTexturePath) {
        const auto result = TakeFileDialogResult();
        if (!result || !result->path)
            continue;
        std::string stored = PathToUtf8(*result->path);
        if (m_hasProject) {
            if (const auto relative =
                    eg::MakeProjectRelativePath(m_project.rootPath, *result->path)) {
                stored = *relative;
            } else if (CopyTextureIntoProject(*result->path, m_project, stored)) {
                SetStatus("Texture copied into the project: " + stored);
            } else {
                SetStatus("Could not copy the texture into the project folder");
                continue;
            }
        }
        m_pendingEventTexturePath = stored;
    }
    ApplyImportMaterialResults();
    ProcessProjectDialogResults(scene, renderer, ownerWindow);
    ResolvePendingSwitch(scene, renderer, ownerWindow);
}

void EditorPanels::ProcessOnePendingAction(const std::uintptr_t ownerWindow)
{
    if (m_pendingFileDialogs.empty())
        return;
    const FileDialogPurpose purpose = m_pendingFileDialogs.front();
    m_pendingFileDialogs.pop_front();
    if (purpose == FileDialogPurpose::SaveProjectFile) {
        m_projectDialogResult = FileDialogResult{
            purpose,
            SaveFileDialog(ownerWindow, L"Save EG Engine Project",
                           std::span<const FileDialogFilter>(kProjectFilters),
                           L"New project")};
        return;
    }
    if (purpose == FileDialogPurpose::OpenProjectFile) {
        m_projectDialogResult = FileDialogResult{
            purpose, OpenFileDialog(ownerWindow, L"Open EG Engine Project",
                                    std::span<const FileDialogFilter>(kProjectFilters))};
        return;
    }
    if (purpose == FileDialogPurpose::SaveAsFolder) {
        m_projectDialogResult = FileDialogResult{
            purpose, PickFolderDialog(ownerWindow, L"Save project copy to folder")};
        return;
    }
    const bool importingModel = purpose == FileDialogPurpose::ImportFbx;
    const auto filters = importingModel ? std::span<const FileDialogFilter>(kModelFilters)
        : IsTextureSlot(purpose) ? std::span<const FileDialogFilter>(kTextureFilters)
                                 : std::span<const FileDialogFilter>(kMaterialFilters);
    const std::wstring_view title = purpose == FileDialogPurpose::EventTexturePath
        ? L"Choose Event Texture"
        : importingModel ? L"Import FBX Model"
                         : L"Choose Material or Texture";
    m_fileDialogResults.push_back({purpose, OpenFileDialog(ownerWindow, title, filters)});
}

void EditorPanels::ApplyMaterialDialogResults(Scene& scene)
{
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose != FileDialogPurpose::ImportFbx &&
           m_fileDialogResults.front().purpose !=
               FileDialogPurpose::ReplaceImportMaterial &&
           m_fileDialogResults.front().purpose != FileDialogPurpose::EventTexturePath) {
        const auto result = TakeFileDialogResult();
        if (!result || !result->path) continue;
        SceneObject* object = scene.FindObject(m_pendingMaterialObjectId);
        if (object == nullptr) {
            SetStatus("Material change cancelled because the target object no longer exists");
            continue;
        }
        const SceneObject before = *object;
        std::string error;
        const std::string selectedPath = PathToUtf8(*result->path);
        const std::string storedPath =
            m_hasProject ? StoredPathForPickedFile(*result->path, m_project) : selectedPath;
        const int slotIndex = m_pendingMaterialSlot;
        m_pendingMaterialSlot = -1;
        Material* target = &object->material;
        if (slotIndex >= 0) {
            if (slotIndex >= static_cast<int>(object->materialSlots.size())) {
                SetStatus("Material change cancelled because the material slot no longer exists");
                continue;
            }
            target = &object->materialSlots[static_cast<std::size_t>(slotIndex)];
        }
        bool changed = false;
        if (result->purpose == FileDialogPurpose::ReplaceMaterial) {
            std::string extension = PathToUtf8(result->path->extension());
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
            if (extension == ".egmat") {
                MaterialDocument document;
                if (!LoadMaterial(*result->path, document, &error)) {
                    SetStatus("Could not replace material: " + error);
                    continue;
                }
                document.material.sourceFile = storedPath;
                *target = std::move(document.material);
            } else {
                ImageData image;
                if (!LoadImage(*result->path, image, &error)) {
                    SetStatus("Could not use image as an albedo texture: " + error);
                    continue;
                }
                Material material;
                material.albedoMap = storedPath;
                *target = std::move(material);
            }
            changed = true;
        } else if (IsTextureSlot(result->purpose)) {
            ImageData image;
            if (!LoadImage(*result->path, image, &error)) {
                SetStatus("Could not replace texture: " + error);
                continue;
            }
            switch (result->purpose) {
            case FileDialogPurpose::ReplaceAlbedoMap:
                target->albedoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceNormalMap:
                target->normalMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceOrmMap:
                target->ormMap = storedPath;
                target->roughnessMap.clear();
                target->metallicMap.clear();
                target->aoMap.clear();
                break;
            case FileDialogPurpose::ReplaceRoughnessMap:
                target->ormMap.clear();
                target->roughnessMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceMetallicMap:
                target->ormMap.clear();
                target->metallicMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceAoMap:
                target->ormMap.clear();
                target->aoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceEmissiveMap:
                target->emissiveMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceHeightMap:
                target->heightMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceSpecularMap:
                target->specularMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailMaskMap:
                target->detailMaskMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailAlbedoMap:
                target->detailAlbedoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailNormalMap:
                target->detailNormalMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatMaskMap:
                target->clearCoatMaskMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatRoughnessMap:
                target->clearCoatRoughnessMap = storedPath;
                break;
            default: break;
            }
            changed = true;
        }
        if (changed) {
            if (!m_runtimeSession.IsPlaying()) {
                m_history.PushObjectEdit(before, *object);
                // Keep linked copies' materials in sync with the edited
                // original (transforms stay per-instance).
                scene.SyncTemplateMaterialFromObject(object->id);
            }
            SetStatus("Material updated for " + object->name);
        }
    }
    m_pendingMaterialObjectId = 0;
    m_pendingMaterialSlot = -1;
}

void EditorPanels::ApplyImportMaterialResults()
{
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose == FileDialogPurpose::ReplaceImportMaterial) {
        const auto result = TakeFileDialogResult();
        const int slotIndex = m_pendingImportMaterialSlot;
        m_pendingImportMaterialSlot = -1;
        if (!result || !result->path) continue;
        std::string error;
        if (!m_importDialog.ApplyMaterialFile(*result->path, slotIndex, &error))
            SetStatus("Could not replace preview material: " + error);
        else
            SetStatus("Material updated in the model preview");
    }
}

void EditorPanels::RecordRecentProject(const std::filesystem::path& manifestPath)
{
    EnsureRecentProjectsLoaded();
    const auto storage = RecentProjectsStoragePath();
    if (!storage.empty())
        m_recentProjects.Record(manifestPath, storage);
}

eg::EditorSettings EditorPanels::CaptureEditorSettings() const
{
    eg::EditorSettings settings;
    settings.hasCamera = true;
    settings.cameraPosition = m_camera.Position();
    settings.cameraForward = m_camera.Forward();
    settings.cameraPivot = m_camera.Pivot();
    settings.showGrid = m_showViewportGrid;
    settings.snapEnabled = m_snapEnabled;
    settings.mouseToEvents = m_playMouseToEvents;
    switch (m_gizmoMode) {
    case GizmoMode::Hand: settings.gizmoMode = "hand"; break;
    case GizmoMode::Translate: settings.gizmoMode = "translate"; break;
    case GizmoMode::Rotate: settings.gizmoMode = "rotate"; break;
    case GizmoMode::Scale: settings.gizmoMode = "scale"; break;
    case GizmoMode::Universal: settings.gizmoMode = "universal"; break;
    }
    return settings;
}

void EditorPanels::ApplyEditorSettings(const eg::EditorSettings& settings)
{
    if (settings.hasCamera) {
        m_camera.SetOrbitPivot(settings.cameraPivot, false);
        m_camera.SetPose(settings.cameraPosition, settings.cameraForward);
    }
    m_showViewportGrid = settings.showGrid;
    m_snapEnabled = settings.snapEnabled;
    m_playMouseToEvents = settings.mouseToEvents;
    if (settings.gizmoMode == "hand")
        m_gizmoMode = GizmoMode::Hand;
    else if (settings.gizmoMode == "rotate")
        m_gizmoMode = GizmoMode::Rotate;
    else if (settings.gizmoMode == "scale")
        m_gizmoMode = GizmoMode::Scale;
    else if (settings.gizmoMode == "universal")
        m_gizmoMode = GizmoMode::Universal;
    else
        m_gizmoMode = GizmoMode::Translate;
}

void EditorPanels::WriteCurrentProjectSettings() const
{
    if (!m_hasProject)
        return;
    eg::EditorSettings settings = CaptureEditorSettings();
    settings.lastSceneName = CurrentSceneName();
    std::string error;
    // Best effort: losing view state must never block saving or switching.
    SaveEditorSettings(settings, m_project.rootPath / "settings" / "editor.json", &error);
}

std::filesystem::path EditorPanels::CurrentSceneDirectory() const
{
    return m_hasProject ? m_project.rootPath : std::filesystem::path{};
}

std::filesystem::path EditorPanels::AssetBaseDirectory() const
{
    return CurrentSceneDirectory();
}

std::optional<FileDialogResult> EditorPanels::TakeFileDialogResult()
{
    if (m_fileDialogResults.empty())
        return std::nullopt;
    FileDialogResult result = std::move(m_fileDialogResults.front());
    m_fileDialogResults.pop_front();
    return result;
}

void EditorPanels::AddRawMouseDelta(const float deltaX, const float deltaY)
{
    m_rawMouseDeltaX += deltaX;
    m_rawMouseDeltaY += deltaY;
}

void EditorPanels::SetMouseDebugCounters(const std::uint64_t rawEvents,
                                         const std::uint64_t rawBatches,
                                         const std::uint64_t cursorCalls)
{
    m_debugRawEvents = rawEvents;
    m_debugRawBatches = rawBatches;
    m_debugCursorCalls = cursorCalls;
}

void EditorPanels::Draw(Scene& scene, SceneViewportRenderer& viewport,
                        eg::render::IRenderer& renderer)
{
    ImGuizmo::BeginFrame();
    m_frameTimeProfiler.AddSample(ImGui::GetIO().DeltaTime);
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(mainViewport->WorkPos);
    ImGui::SetNextWindowSize(mainViewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    constexpr ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("EGEngineRoot", nullptr, rootFlags);

    m_frameDirty = IsSceneDirty(scene);
    UpdateWindowTitle(m_ownerWindow, m_frameDirty);
    DrawSceneToolbar(scene, renderer);
    DrawUnsavedChangesPrompt();
    DrawRestorePrompt(scene);
    if (!m_startupRecoveryChecked) {
        m_startupRecoveryChecked = true;
        if (!m_hasProject)
            CheckForRecovery();
    }
    m_autosaveTimer += ImGui::GetIO().DeltaTime;
    if (m_autosaveTimer >= 60.0F) {
        m_autosaveTimer = 0.0F;
        if (m_frameDirty && !m_runtimeSession.IsPlaying() && !ImGui::IsAnyItemActive() &&
            !m_pendingSwitch.has_value()) {
            std::string autosaveError;
            if (!WriteRecovery(scene, CurrentRecoveryPath(), &autosaveError))
                SetStatus("Autosave failed: " + autosaveError);
        }
    }
    const ImGuiIO& inputIo = ImGui::GetIO();
    m_playRayComputedThisFrame = false;
    // Regaining focus counts as a resume for the event sheets (one tick).
    if (!m_appFocused && !inputIo.AppFocusLost && m_runtimeSession.IsPlaying())
        m_sceneRuntime.NotifyResumed();
    m_appFocused = !inputIo.AppFocusLost;
    const bool anyPopupOpen = ImGui::IsPopupOpen(
        nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool samplingInput = m_runtimeSession.IsPlaying() &&
        !m_runtimeSession.IsPaused() && !inputIo.WantTextInput && !inputIo.AppFocusLost &&
        !anyPopupOpen;
    if (samplingInput) {
        // The hover conditions need this frame's ray: compute it now (with
        // the size drawn so far) so the first tick of the frame already
        // picks. In Events view the viewport is not drawn, so the last
        // drawn size/position is all there is.
        if (!m_playRayComputedThisFrame && m_playViewportWidth > 1.0F &&
            m_playViewportHeight > 1.0F && PlayRuntime() != nullptr &&
            (PlayRuntime()->Sheet().mouse.objectPick ||
             PlayRuntime()->Sheet().mouse.ground)) {
            Vec3 rayOrigin{};
            Vec3 rayDirection{};
            const float rayScreenX = m_cursorLockDecision.lockedByGame
                ? m_playViewportX + m_playViewportWidth * 0.5F
                : inputIo.MousePos.x;
            const float rayScreenY = m_cursorLockDecision.lockedByGame
                ? m_playViewportY + m_playViewportHeight * 0.5F
                : inputIo.MousePos.y;
            if (viewport.MakeRay(rayScreenX, rayScreenY, m_playViewportX, m_playViewportY,
                                 m_playViewportWidth, m_playViewportHeight, rayOrigin,
                                 rayDirection)) {
                m_playRayOrigin[0] = rayOrigin.x;
                m_playRayOrigin[1] = rayOrigin.y;
                m_playRayOrigin[2] = rayOrigin.z;
                m_playRayDirection[0] = rayDirection.x;
                m_playRayDirection[1] = rayDirection.y;
                m_playRayDirection[2] = rayDirection.z;
                m_playRayValid = true;
                m_playRayComputedThisFrame = true;
            } else {
                m_playRayValid = false;
            }
        }
        InputSnapshot frameInput = eg::editor::SampleKeyboard();
        if (inputIo.KeyAlt) {
            // Alt hands the mouse back to the editor: the events see none of
            // it, and a held button stays ignored until it is released.
            m_inputLatch.ReleaseMouse();
            m_playMouseHeld = 0;
        } else {
            // The events see a mouse button only when its press started in
            // the viewport (D4); releases always pass so nothing stays stuck.
            eg::editor::MouseSampleContext mouseContext;
            mouseContext.viewportX = m_playViewportX;
            mouseContext.viewportY = m_playViewportY;
            mouseContext.viewportWidth = m_playViewportWidth;
            mouseContext.viewportHeight = m_playViewportHeight;
            mouseContext.captureAllowed = m_playMouseToEvents &&
                PlayUsesMouse() && m_playViewportHovered &&
                !m_playViewGizmoHovered && !anyPopupOpen && !inputIo.WantTextInput &&
                !ImGuizmo::IsOver() && !ImGuizmo::IsUsing();
            mouseContext.locked = m_cursorLockDecision.lockedByGame;
            mouseContext.rayFromCenter = m_cursorLockDecision.lockedByGame;
            mouseContext.rayValid = m_playRayValid;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                mouseContext.rayOrigin[axis] = m_playRayOrigin[axis];
                mouseContext.rayDirection[axis] = m_playRayDirection[axis];
            }
            frameInput.mouse = eg::editor::SampleMouse(mouseContext);
            if (m_cursorLockDecision.discardNextDelta) {
                // The cursor jumped because the mode changed: drop that delta.
                frameInput.mouse.deltaX = 0.0F;
                frameInput.mouse.deltaY = 0.0F;
            } else if (m_cursorLockDecision.effective == eg::CursorMode::Locked) {
                // The clipped cursor cannot move; use the raw device delta.
                frameInput.mouse.deltaX = std::clamp(m_rawMouseDeltaX,
                    -eg::kMaxMouseDeltaPerFrame, eg::kMaxMouseDeltaPerFrame);
                frameInput.mouse.deltaY = std::clamp(m_rawMouseDeltaY,
                    -eg::kMaxMouseDeltaPerFrame, eg::kMaxMouseDeltaPerFrame);
            }
            m_playMouseHeld |= frameInput.mouse.pressedEdge;
            m_playMouseHeld &=
                static_cast<std::uint8_t>(~frameInput.mouse.releasedEdge);
            frameInput.mouse.down &= m_playMouseHeld;
        }
        m_inputLatch.BeginFrame(frameInput);
    } else if (m_runtimeSession.IsPlaying()) {
        m_playMouseHeld = 0;
        m_inputLatch.ReleaseAll(); // no stuck keys while unfocused, typing or in a dialog
    }
    if (eg::EventRuntime* playRuntime = PlayRuntime())
        playRuntime->SetDebugTrace(m_runtimeSession.IsPlaying() &&
                                   m_centerView == CenterView::Events);
    m_runtimeSession.AdvanceClock(ImGui::GetIO().DeltaTime,
                                  [this](double fixedDelta) {
                                      if (Scene* active = m_sceneRuntime.ActiveScene())
                                          m_interpolator.Capture(*active);
                                      m_sceneRuntime.Tick(static_cast<float>(fixedDelta),
                                                          m_inputLatch.ConsumeForTick());
                                  });
    if (m_playSceneSwitched) {
        // A tick switched scenes: prewarm the new top scene once per frame.
        m_playSceneSwitched = false;
        NotePlaySceneStarted(renderer);
    }
    // Cursor decision once per frame: the events ask, the policy decides.
    {
        eg::CursorLockInputs lockInputs;
        lockInputs.requested = PlayRuntime() != nullptr
            ? PlayRuntime()->RequestedCursorMode()
            : eg::CursorMode::Normal;
        lockInputs.playing = m_runtimeSession.IsPlaying();
        lockInputs.paused = m_runtimeSession.IsPaused();
        lockInputs.windowFocused = !inputIo.AppFocusLost;
        lockInputs.altHeld = inputIo.KeyAlt;
        lockInputs.blockedByUi = anyPopupOpen || inputIo.WantTextInput;
        lockInputs.cameraFlying = m_camera.IsFlying();
        m_cursorLockDecision =
            eg::ResolveCursorLock(lockInputs, m_cursorLockDecision.effective);
    }
    Scene& frameScene = m_sceneRuntime.ActiveScene() != nullptr
        ? *m_sceneRuntime.ActiveScene() : scene;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, 0.0F));
    const ImVec2 available = ImGui::GetContentRegionAvail();
    constexpr float splitterSize = 6.0F;
    const float scale = std::clamp(available.x / 760.0F, 0.35F, 1.0F);
    const float minObjects = 160.0F * scale;
    const float minProperties = 260.0F * scale;
    const float minScene = 280.0F * scale;
    const float maxObjects = (std::max)(minObjects,
        available.x - minProperties - minScene - splitterSize * 2.0F);
    m_objectsPanelWidth = std::clamp(m_objectsPanelWidth, minObjects, maxObjects);
    const float maxProperties = (std::max)(minProperties,
        available.x - m_objectsPanelWidth - minScene - splitterSize * 2.0F);
    m_propertiesPanelWidth = std::clamp(m_propertiesPanelWidth, minProperties, maxProperties);
    const float sceneWidth = (std::max)(1.0F,
        available.x - m_objectsPanelWidth - m_propertiesPanelWidth - splitterSize * 2.0F);
    const float minSceneHeight = (std::min)(120.0F,
        (std::max)(1.0F, available.y - 54.0F));
    const float maxConsoleHeight = (std::max)(48.0F,
        (std::min)(available.y - minSceneHeight - splitterSize, available.y * 0.5F));
    const float consoleHeight = std::clamp(m_consolePanelHeight, 48.0F, maxConsoleHeight);
    const float sceneHeight = (std::max)(minSceneHeight,
        available.y - consoleHeight - splitterSize);

    ImGui::BeginChild("ObjectsPanelHost", ImVec2(m_objectsPanelWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    DrawObjectList(frameScene);
    ImGui::EndChild();
    ImGui::SameLine(0.0F, 0.0F);
    m_objectsPanelWidth = std::clamp(m_objectsPanelWidth +
        DrawSplitter("ObjectsSceneSplitter", ImVec2(splitterSize, sceneHeight), true),
        minObjects, maxObjects);
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::BeginChild("ScenePanelHost", ImVec2(sceneWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    if (m_centerView == CenterView::Events)
        DrawEventSheet(frameScene);
    else
        DrawViewport(frameScene, viewport, renderer);
    ImGui::EndChild();
    ImGui::SameLine(0.0F, 0.0F);
    m_propertiesPanelWidth = std::clamp(m_propertiesPanelWidth -
        DrawSplitter("ScenePropertiesSplitter", ImVec2(splitterSize, sceneHeight), true),
        minProperties, maxProperties);
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::BeginChild("PropertiesPanelHost", ImVec2(m_propertiesPanelWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    DrawProperties(frameScene, renderer);
    ImGui::EndChild();

    const float consoleDragDelta =
        DrawSplitter("MainConsoleSplitter", ImVec2(available.x, splitterSize), false);
    m_consolePanelHeight = std::clamp(m_consolePanelHeight - consoleDragDelta,
        48.0F, maxConsoleHeight);
    DrawConsole(consoleHeight);
    ImGui::PopStyleVar();
    ImGui::End();
    ImGui::PopStyleVar(2);

    if (!m_importDialog.IsOpen() && !m_fileDialogResults.empty() &&
        m_fileDialogResults.front().purpose == FileDialogPurpose::ImportFbx) {
        if (const auto result = TakeFileDialogResult(); result && result->path)
            m_importDialog.BeginImport(*result->path);
    }
    m_importDialog.Draw(renderer, m_modelCache);
    if (const auto slot = m_importDialog.TakeReplaceMaterialRequest(); slot) {
        m_pendingImportMaterialSlot = *slot;
        QueueFileDialog(FileDialogPurpose::ReplaceImportMaterial);
    }
    if (m_importDialog.ConsumeApplyRequest())
        ApplyModelImport(scene);
    // Raw mouse delta is collected for the whole frame (events and camera);
    // clear it here so it cannot pile up when the viewport is not drawn.
    m_rawMouseDeltaX = 0.0F;
    m_rawMouseDeltaY = 0.0F;
}

void EditorPanels::NotePlaySceneStarted(eg::render::IRenderer& renderer)
{
    const eg::EventRuntime* runtime = PlayRuntime();
    if (runtime == nullptr)
        return;
    for (const eg::MaterialPrewarmRequest& request : runtime->PrewarmRequests())
        renderer.PrewarmMaterial(request.material, request.variantMask);
    if (runtime->PrewarmOverflowed())
        m_consoleMessages.push_back(
            "Some texture swap combinations are not prewarmed; they will load on first use");
    if (runtime->DroppedRowCount() > 0) {
        m_consoleMessages.push_back(
            std::to_string(runtime->DroppedRowCount()) +
            " rows will not run because of invalid expressions");
    }
}

bool EditorPanels::LoadPlayScene(void* context, const std::string& name, Scene& outScene)
{
    EditorPanels& self = *static_cast<EditorPanels*>(context);
    if (!self.m_hasProject) {
        // Without a project only the scene that started Play exists (its
        // name is empty), reloadable from the copy taken at Play start.
        if (name.empty() && self.m_untitledPlayScene.has_value()) {
            outScene = *self.m_untitledPlayScene;
            return true;
        }
        return false;
    }
    for (const ProjectScene& entry : self.m_project.scenes) {
        if (entry.name != name)
            continue;
        std::string error;
        if (!DeserializeScene(entry.document, outScene, &error)) {
            self.m_consoleMessages.push_back(
                "Could not load scene '" + name + "': " + error);
            return false;
        }
        return true;
    }
    return false;
}

void EditorPanels::PlaySceneSwitch(void* context, SceneRuntime& runtime)
{
    (void)runtime;
    EditorPanels* panels = static_cast<EditorPanels*>(context);
    panels->m_interpolator.Clear();
    panels->m_playSceneSwitched = true;
}

void EditorPanels::DrawSceneToolbar(Scene& scene, eg::render::IRenderer& renderer)
{
    ImGuiIO& io = ImGui::GetIO();
    EnsureRecentProjectsLoaded();
    constexpr float kToggleWidth = 72.0F;
    constexpr float kAddLightWidth = 96.0F;
    const float toolbarSpacing = ImGui::GetStyle().ItemSpacing.x;
    const float rightButtonsWidth = kAddLightWidth + kToggleWidth * 2.0F + toolbarSpacing * 2.0F;
    const bool command = io.KeyCtrl || io.KeySuper;
    const bool shortcutAllowed = !m_runtimeSession.IsPlaying() && !io.WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGuizmo::IsUsing() && !m_addLightPopupOpen;
    // repeat=false: holding a shortcut key must not fire the action over
    // and over (each save rewrites the file and appends a console line).
    const bool saveShortcut =
        shortcutAllowed && command && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false);
    const bool saveAsShortcut =
        shortcutAllowed && command && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false);
    const bool openShortcut =
        shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_O, false);
    const bool newProjectShortcut =
        shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_N, false);

    const auto doSave = [&]() {
        // Save always saves the project. The first save asks where the
        // project file lives; later saves write straight back to it.
        if (!m_hasProject) {
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            SetStatus("Choose where to save the project");
            return;
        }
        SaveCurrentSceneAndProject(scene);
    };
    const auto doSaveAs = [&]() {
        if (!m_hasProject) {
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            return;
        }
        QueueFileDialog(FileDialogPurpose::SaveAsFolder);
    };
    const auto doOpenProject = [&]() { QueueFileDialog(FileDialogPurpose::OpenProjectFile); };
    const auto doNewProject = [&]() {
        PendingProjectSwitch pending;
        pending.kind = PendingProjectSwitch::Kind::NewProject;
        RequestSwitch(std::move(pending), scene);
    };
    const auto doNewScene = [&]() {
        if (m_hasProject) {
            PendingProjectSwitch pending;
            pending.kind = PendingProjectSwitch::Kind::NewSceneInProject;
            RequestSwitch(std::move(pending), scene);
        } else {
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            scene.ReplaceObjects({});
            scene.ReplaceHemisphereLights({});
            m_propertyEditActive = false;
            m_propertyEditObjectId = 0;
            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
            m_selectedObjectId = 0;
            m_selectedObjectIds.clear();
            NoteSceneSaved(scene);
            SetStatus("New scene");
        }
    };
    if (saveShortcut)
        doSave();
    if (saveAsShortcut)
        doSaveAs();
    if (openShortcut)
        doOpenProject();
    if (newProjectShortcut)
        doNewProject();

    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const auto buttonWidth = [](const char* label) {
        return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0F;
    };
    const float arrowWidth = ImGui::GetFrameHeight();
    const float wLoad = buttonWidth("Load");
    const float wRenameBtn = buttonWidth("Rename");
    const float wNewSceneBtn = buttonWidth("New Scene");
    const float wNewProjectBtn = buttonWidth("New Project");
    const float wSaveAsBtn = buttonWidth("Save As");
    const float wSaveBtn = buttonWidth("Save");
    const float rightGroupWidth =
        wNewSceneBtn + wNewProjectBtn + wSaveAsBtn + wSaveBtn + spacing * 3.0F;
    const float available = ImGui::GetContentRegionAvail().x;
    const float sceneBarWidth =
        190.0F + arrowWidth * 2.0F + wRenameBtn + spacing * 3.0F;
    float comboWidth = std::clamp(available * 0.23F, 160.0F, 300.0F);
    bool collapseRightGroup = false;
    if (sceneBarWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
        available) {
        comboWidth = (std::max)(140.0F,
                                available - sceneBarWidth - wLoad - spacing * 3.0F -
                                    rightGroupWidth);
        if (sceneBarWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
            available)
            collapseRightGroup = true;
    }
    const float rightWidth = collapseRightGroup ? buttonWidth("...") : rightGroupWidth;
    DrawSceneSwitcher(scene);
    ImGui::SameLine();
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    if (ImGui::Button("Load", ImVec2(wLoad, 0.0F)))
        doOpenProject();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboWidth);
    const std::string comboPreview = m_hasProject ? m_project.DisplayName() : "Recent projects";
    if (ImGui::BeginCombo("##ProjectSwitcher", comboPreview.c_str())) {
        // Two projects can share a display name (same .egproj name in
        // different folders): give each row its own ID and show the parent
        // folder when the plain name would be ambiguous.
        std::unordered_map<std::string, int> stemCounts;
        for (const std::filesystem::path& recent : m_recentProjects.Paths())
            ++stemCounts[eg::PathToUtf8(recent.stem())];
        for (const std::filesystem::path& recent : m_recentProjects.Paths()) {
            const std::string fullPath = eg::PathToUtf8(recent);
            std::string label = eg::PathToUtf8(recent.stem());
            if (stemCounts[label] > 1) {
                const std::string parent = eg::PathToUtf8(recent.parent_path().filename());
                if (!parent.empty())
                    label += "  (" + parent + ")";
            }
            const bool selected = m_hasProject && recent == m_project.manifestPath;
            ImGui::PushID(fullPath.c_str());
            if (ImGui::Selectable(label.c_str(), selected))
                StageOpenProject(recent, scene);
            ImGui::PopID();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", fullPath.c_str());
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - rightWidth);
    if (!collapseRightGroup) {
        if (ImGui::Button("New Scene", ImVec2(wNewSceneBtn, 0.0F)))
            doNewScene();
        ImGui::SameLine();
        if (ImGui::Button("New Project", ImVec2(wNewProjectBtn, 0.0F)))
            doNewProject();
        ImGui::SameLine();
        if (ImGui::Button("Save As", ImVec2(wSaveAsBtn, 0.0F)))
            doSaveAs();
        ImGui::SameLine();
        if (ImGui::Button("Save", ImVec2(wSaveBtn, 0.0F)))
            doSave();
    } else if (ImGui::BeginMenu("...")) {
        if (ImGui::MenuItem("New Scene"))
            doNewScene();
        if (ImGui::MenuItem("New Project"))
            doNewProject();
        if (ImGui::MenuItem("Save As"))
            doSaveAs();
        if (ImGui::MenuItem("Save"))
            doSave();
        ImGui::EndMenu();
    }
    ImGui::EndDisabled();
    ImGui::NewLine();
    ToolbarFlow toolbar;
    if (!m_runtimeSession.IsPlaying()) {
        toolbar.Place(62.0F);
        if (ImGui::Button("Play")) {
            EnsureModelsUploaded(scene, renderer);
            if (m_modelCache.HasPending()) {
                SetStatus("Models are still loading");
            } else {
                // Refresh the stored document of the open scene so a switch back
                // to it loads the current edits, not the last save.
                if (m_hasProject && m_currentSceneIndex < m_project.scenes.size()) {
                    std::string document;
                    std::string error;
                    if (SerializeScene(scene, document, &error))
                        m_project.scenes[m_currentSceneIndex].document = std::move(document);
                }
                if (m_hasProject)
                    m_untitledPlayScene.reset();
                else
                    m_untitledPlayScene = scene;
                m_runtimeSession.StartClockOnly();
                m_interpolator.Clear();
                m_sceneRuntime.SetSwitchSink(&EditorPanels::PlaySceneSwitch, this);
                m_inputLatch.ReleaseAll();
                EventRuntimeSettings runtimeSettings;
                runtimeSettings.bounds = {&m_modelCache, RuntimeModelBounds};
                runtimeSettings.mesh = {&m_modelCache, RuntimeCollisionMesh};
                runtimeSettings.sceneProvider = {this, &EditorPanels::LoadPlayScene};
                runtimeSettings.logSink = RuntimeLogSink;
                runtimeSettings.logContext = &m_consoleMessages;
                runtimeSettings.projectRoot = m_project.rootPath;
                runtimeSettings.sceneName = CurrentSceneName();
                if (m_hasProject) {
                    for (const ProjectScene& entry : m_project.scenes)
                        runtimeSettings.sceneNames.push_back(entry.name);
                }
                m_sceneRuntime.Start(CurrentSceneName(), Scene(scene), runtimeSettings);
                m_playSceneSwitched = false;
                NotePlaySceneStarted(renderer);
                SetStatus("Play mode (fixed 60 Hz)");
            }
        }
        toolbar.Record();
    } else {
        if (m_runtimeSession.IsPaused()) {
            toolbar.Place(76.0F);
            if (ImGui::Button("Resume")) {
                m_runtimeSession.Resume();
                m_sceneRuntime.NotifyResumed();
                m_inputLatch.ReleaseAll();
                SetStatus("Runtime resumed");
            }
            toolbar.Record();
        } else {
            toolbar.Place(68.0F);
            if (ImGui::Button("Pause")) {
                m_runtimeSession.Pause();
                m_inputLatch.ReleaseAll();
                SetStatus("Runtime paused");
            }
            toolbar.Record();
        }
        toolbar.Place(60.0F);
        if (ImGui::Button("Stop")) {
            m_runtimeSession.Stop();
            m_sceneRuntime.Stop();
            m_untitledPlayScene.reset();
            m_interpolator.Clear();
            renderer.ClearMaterialCache();
            m_inputLatch.ReleaseAll();
            SetStatus("Edit mode");
        }
        toolbar.Record();
        toolbar.Place(112.0F);
        ImGui::TextDisabled("%llu fixed ticks",
                            static_cast<unsigned long long>(m_runtimeSession.TickCount()));
        toolbar.Record();
        toolbar.Place(190.0F);
        ImGui::Checkbox("Mouse to events", &m_playMouseToEvents);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Hand the viewport mouse to the event sheets during Play.\n"
                              "Hold Alt to use the editor mouse temporarily.");
        toolbar.Record();
    }
    if (!m_hasProject && !m_runtimeSession.IsPlaying()) {
        constexpr const char* untitledHint =
            "Untitled project - press Save to choose where it lives";
        toolbar.Place(ImGui::CalcTextSize(untitledHint).x);
        ImGui::TextDisabled("%s", untitledHint);
        toolbar.Record();
    }
    {
        std::string statusText;
        if (m_hasProject) {
            statusText = "Project " + m_project.DisplayName();
            if (m_frameDirty)
                statusText += " *";
        }
        if (!m_status.empty()) {
            if (!statusText.empty())
                statusText += "  |  ";
            statusText += m_status;
        }
        if (!statusText.empty()) {
            // Keep the status clear of the right-aligned buttons: ellipsis-
            // truncate it to the space left before them.
            const float rightGroupStart =
                ImGui::GetWindowContentRegionMax().x - rightButtonsWidth;
            const float available = rightGroupStart - ImGui::GetCursorPosX() -
                ImGui::GetStyle().ItemSpacing.x * 2.0F;
            std::string shown = statusText;
            if (ImGui::CalcTextSize(shown.c_str()).x > available) {
                while (!shown.empty() &&
                       ImGui::CalcTextSize((shown + "...").c_str()).x > available) {
                    shown.pop_back();
                    while (!shown.empty() &&
                           (static_cast<unsigned char>(shown.back()) & 0xc0U) == 0x80U)
                        shown.pop_back(); // keep UTF-8 sequences whole
                }
                shown += "...";
            }
            if (!shown.empty() && available > 0.0F &&
                ImGui::CalcTextSize(shown.c_str()).x <= available) {
                toolbar.Place(ImGui::CalcTextSize(shown.c_str()).x);
                ImGui::TextDisabled("%s", shown.c_str());
            }
        }
    }
    // Add Light sits at the far right of the toolbar row, past the status.
    // Events/Scene toggles sit just to its left.
    {
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - kAddLightWidth -
                             toolbarSpacing - kToggleWidth * 2.0F - toolbarSpacing);
        const auto toggle = [this](const char* label, const CenterView view) {
            const bool active = m_centerView == view;
            if (active)
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(label, ImVec2(kToggleWidth, 0.0F)) && !active)
                SwitchCenterView(view);
            if (active)
                ImGui::PopStyleColor();
        };
        toggle("Events", CenterView::Events);
        ImGui::SameLine();
        toggle("Scene", CenterView::Scene);
    }
    {
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - kAddLightWidth);
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Add Light", ImVec2(kAddLightWidth, 0.0F))) {
            m_addLightPopupRequested = true;
            m_chooseLightOpen = false;
            m_pendingLightKind = PendingLightKind::None;
            m_newHemisphereLight = HemisphereLight{};
            m_newDirectionalLight = DirectionalLight{};
            m_editHemisphereLights.clear();
            m_editDirectionalLights.clear();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
            m_runtimeSession.IsPlaying())
            ImGui::SetTooltip("Cannot add lights while playing");
    }

    if (shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_Z)) {
        if (io.KeyShift) m_history.Redo(scene);
        else m_history.Undo(scene);
        m_eventSheetPanel.RefreshAfterHistory(scene.Events());
    } else if (shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_Y)) {
        m_history.Redo(scene);
        m_eventSheetPanel.RefreshAfterHistory(scene.Events());
    }
    // During Play the panels show the runtime scene: a created (or deleted)
    // instance must not clear the selection against the edit scene.
    const Scene* selectionScene = &scene;
    if (m_sceneRuntime.ActiveScene() != nullptr)
        selectionScene = m_sceneRuntime.ActiveScene();
    if (selectionScene->FindObject(m_selectedObjectId) == nullptr) {
        m_selectedObjectId = 0;
        m_selectedObjectIds.clear();
    }
    DrawSceneRenamePopup(scene);
    DrawAddLightPopup(scene);
}

void EditorPanels::DrawHemisphereLightFields(HemisphereLight& light)
{
    ImGui::Checkbox("Enabled", &light.enabled);
    char name[256]{};
    const auto nameLength = light.name.size() < sizeof(name) - 1
        ? light.name.size()
        : sizeof(name) - 1;
    light.name.copy(name, nameLength);
    if (ImGui::InputText("Name", name, sizeof(name)))
        light.name = name;
    ImGui::ColorEdit3("Sky Color", &light.skyColor.x);
    ImGui::ColorEdit3("Ground Color", &light.groundColor.x);
    NumericFloat("Intensity", light.intensity, 0.1F, 0.0F, 8.0F);
    ImGui::InputFloat3("Up Direction", &light.up.x);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Direction treated as sky-up; normalized on apply");
}

void EditorPanels::DrawDirectionalLightFields(DirectionalLight& light)
{
    ImGui::Checkbox("Enabled", &light.enabled);
    ImGui::ColorEdit3("Color", &light.color.x);
    NumericFloat("Intensity", light.intensity, 0.1F, 0.0F, 16.0F);
    ImGui::Checkbox("Shadows", &light.shadowsEnabled);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Cast shadows from this light (its own shadow map)");
    if (light.shadowsEnabled) {
        static const char* qualityItems[] = {"Low (512)", "Medium (1024)",
                                             "High (2048)"};
        int qualityValue = static_cast<int>(light.shadowQuality);
        ImGui::SetNextItemWidth(180.0F);
        if (ImGui::BeginCombo("Shadow Quality", qualityItems[qualityValue])) {
            for (int index = 0; index < 3; ++index) {
                if (ImGui::Selectable(qualityItems[index], index == qualityValue))
                    qualityValue = index;
            }
            ImGui::EndCombo();
        }
        light.shadowQuality = static_cast<ShadowQuality>(qualityValue);
        NumericFloat("Shadow Strength", light.shadowStrength, 0.05F, 0.0F, 1.0F);
        NumericFloat("Shadow Bias", light.shadowBias, 0.0005F, 0.0F, 0.1F, "%.4f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "Raises the shadow threshold; increase if surfaces show stripes");
    }
    ImGui::Checkbox("Show Shadow Volume", &light.showShadowVolume);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Draw the aim box showing where this light points");
}

void EditorPanels::DrawAddLightPopup(Scene& scene)
{
    if (m_addLightPopupRequested) {
        ImGui::OpenPopup("Add Light");
        m_addLightPopupRequested = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),
                            ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    const bool open = ImGui::BeginPopupModal("Add Light", nullptr,
                                             ImGuiWindowFlags_AlwaysAutoResize);
    m_addLightPopupOpen = open;
    if (!open)
        return;

    constexpr float chooseWidth = 140.0F;
    ImGui::SetCursorPosX((ImGui::GetWindowContentRegionMax().x - chooseWidth) * 0.5F);
    if (ImGui::Button("Choose Light", ImVec2(chooseWidth, 0.0F)))
        m_chooseLightOpen = !m_chooseLightOpen;

    if (m_chooseLightOpen) {
        ImGui::Separator();
        if (ImGui::Button("Hemisphere Light"))
            m_pendingLightKind = PendingLightKind::Hemisphere;
        ImGui::SameLine();
        if (ImGui::Button("Directional Light"))
            m_pendingLightKind = PendingLightKind::Directional;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "Positioned and aimed in the viewport like other objects");
    }

    if (m_pendingLightKind == PendingLightKind::Hemisphere) {
        ImGui::SeparatorText("New Hemisphere Light");
        ImGui::PushID("newHemisphereLight");
        DrawHemisphereLightFields(m_newHemisphereLight);
        ImGui::PopID();
    } else if (m_pendingLightKind == PendingLightKind::Directional) {
        ImGui::SeparatorText("New Directional Light");
        ImGui::PushID("newDirectionalLight");
        DrawDirectionalLightFields(m_newDirectionalLight);
        ImGui::PopID();
    }

    ImGui::Separator();
    ImGui::BeginDisabled(m_pendingLightKind == PendingLightKind::None ||
                         m_runtimeSession.IsPlaying());
    if (ImGui::Button("Apply")) {
        if (!m_runtimeSession.IsPlaying()) {
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            if (m_pendingLightKind == PendingLightKind::Hemisphere) {
                HemisphereLight light = m_newHemisphereLight;
                light.up = NormalizeOr(light.up, {0.0F, 1.0F, 0.0F});
                if (light.name.empty())
                    light.name = "Hemisphere Light";
                const std::string baseName = light.name;
                std::uint32_t suffix = 2;
                while (std::any_of(scene.HemisphereLights().begin(),
                                   scene.HemisphereLights().end(),
                                   [&light](const HemisphereLight& existing) {
                                       return existing.name == light.name;
                                   })) {
                    light.name = baseName + " " + std::to_string(suffix++);
                }
                const std::uint64_t id = scene.AddHemisphereLight();
                if (HemisphereLight* stored = scene.FindHemisphereLight(id)) {
                    light.id = id;
                    *stored = light;
                    SetStatus("Added hemisphere light '" + light.name + "'");
                }
            } else if (m_pendingLightKind == PendingLightKind::Directional) {
                const std::uint64_t id = scene.AddDirectionalLight();
                if (SceneObject* created = scene.FindObject(id)) {
                    created->directionalLight = m_newDirectionalLight;
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                    SetStatus("Added directional light '" + created->name + "'");
                }
            }
            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        }
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        m_newHemisphereLight = HemisphereLight{};
        m_newDirectionalLight = DirectionalLight{};
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        m_newHemisphereLight = HemisphereLight{};
        m_newDirectionalLight = DirectionalLight{};
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) {
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        ImGui::CloseCurrentPopup();
    }

    // Existing lights: each entry edits a temporary copy; Apply writes it
    // back as one snapshot history step, Delete removes the light. IDs are
    // collected first because Apply/Delete mutate the underlying lists.
    ImGui::SeparatorText("Lights in Scene");
    bool anyLight = false;
    {
        std::vector<std::uint64_t> hemisphereIds;
        for (const HemisphereLight& light : scene.HemisphereLights())
            hemisphereIds.push_back(light.id);
        for (const std::uint64_t lightId : hemisphereIds) {
            HemisphereLight* stored = scene.FindHemisphereLight(lightId);
            if (stored == nullptr)
                continue;
            anyLight = true;
            HemisphereLight& edit =
                m_editHemisphereLights.try_emplace(lightId, *stored).first->second;
            ImGui::PushID(static_cast<int>(lightId & 0x7fffffffULL));
            if (ImGui::TreeNodeEx(stored->name.c_str())) {
                DrawHemisphereLightFields(edit);
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                if (ImGui::Button("Apply")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    HemisphereLight updated = edit;
                    updated.id = lightId;
                    updated.up = NormalizeOr(updated.up, {0.0F, 1.0F, 0.0F});
                    if (updated.name.empty())
                        updated.name = stored->name;
                    const std::string baseName = updated.name;
                    std::uint32_t suffix = 2;
                    while (std::any_of(
                        scene.HemisphereLights().begin(),
                        scene.HemisphereLights().end(),
                        [&updated, lightId](const HemisphereLight& existing) {
                            return existing.id != lightId &&
                                existing.name == updated.name;
                        })) {
                        updated.name = baseName + " " + std::to_string(suffix++);
                    }
                    if (HemisphereLight* target = scene.FindHemisphereLight(lightId)) {
                        *target = updated;
                        edit = updated;
                        SetStatus("Updated hemisphere light '" + updated.name + "'");
                    }
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::string deletedName = stored->name;
                    if (scene.RemoveHemisphereLight(lightId)) {
                        m_editHemisphereLights.erase(lightId);
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        SetStatus("Deleted hemisphere light '" + deletedName + "'");
                    }
                }
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    {
        std::vector<std::uint64_t> directionalIds;
        for (const SceneObject& object : scene.Objects()) {
            if (object.type == ObjectType::DirectionalLight)
                directionalIds.push_back(object.id);
        }
        for (const std::uint64_t objectId : directionalIds) {
            SceneObject* object = scene.FindObject(objectId);
            if (object == nullptr)
                continue;
            anyLight = true;
            DirectionalLight& edit = m_editDirectionalLights
                .try_emplace(objectId, object->directionalLight)
                .first->second;
            ImGui::PushID(
                static_cast<int>((objectId ^ 0x40000000ULL) & 0x7fffffffULL));
            if (ImGui::TreeNodeEx(object->name.c_str())) {
                DrawDirectionalLightFields(edit);
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                if (ImGui::Button("Apply")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    if (SceneObject* target = scene.FindObject(objectId)) {
                        target->directionalLight = edit;
                        SetStatus("Updated directional light '" + target->name + "'");
                    }
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::string deletedName = object->name;
                    if (scene.RemoveObject(objectId)) {
                        m_editDirectionalLights.erase(objectId);
                        if (m_selectedObjectId == objectId)
                            m_selectedObjectId = 0;
                        std::erase(m_selectedObjectIds, objectId);
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        SetStatus("Deleted directional light '" + deletedName + "'");
                    }
                }
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if (!anyLight)
        ImGui::TextDisabled(
            "No lights yet: the default sun and ambient gradient are used.");

    ImGui::EndPopup();
}

void EditorPanels::SetStatus(std::string message)
{
    m_status = message;
    // Never flood the console with the same line back to back (a repeated
    // action or a per-frame warning would otherwise fill the log).
    if (!m_consoleMessages.empty() && m_consoleMessages.back() == message)
        return;
    m_consoleMessages.push_back(std::move(message));
    if (m_consoleMessages.size() > 100)
        m_consoleMessages.pop_front();
}

void EditorPanels::DrawConsole(const float height)
{
    if (!ImGui::BeginChild("ConsolePanel", ImVec2(0.0F, height), ImGuiChildFlags_Borders)) {
        ImGui::EndChild();
        return;
    }
    ImGui::TextUnformatted("Console / Log");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) m_consoleMessages.clear();
    ImGui::Separator();
    for (const std::string& message : m_consoleMessages)
        ImGui::TextWrapped("%s", message.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0F);
    ImGui::EndChild();
}

void EditorPanels::DrawObjectList(Scene& scene)
{
    ImGui::BeginChild("ObjectsPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    if (ImGui::BeginTabBar("ObjectsLibraryTabs")) {
    if (ImGui::BeginTabItem("Objects")) {

    ImGui::TextUnformatted("Objects");
    if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_SCENE_OBJECT");
            payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
            const auto childId = *static_cast<const std::uint64_t*>(payload->Data);
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            if (scene.SetParent(childId, 0)) m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                   payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
            const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            const std::uint64_t id = scene.Instantiate(templateId);
            if (id != 0) {
                m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = id;
                m_selectedObjectIds = {id};
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::Separator();
    if (ImGui::BeginPopupContextWindow("ObjectListContext", ImGuiPopupFlags_MouseButtonRight)) {
        if (ImGui::BeginMenu("Add Object")) {
        if (ImGui::BeginMenu("Default Shapes")) {
            const auto addObject = [this, &scene](const ObjectType type) {
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t templateId = scene.FindOrCreateTemplate(type);
                const std::uint64_t id = scene.Instantiate(templateId);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = id;
                m_selectedObjectIds = {id};
            };
            if (ImGui::MenuItem("Cube"))
                addObject(ObjectType::Cube);
            if (ImGui::MenuItem("Capsule"))
                addObject(ObjectType::Capsule);
            if (ImGui::MenuItem("Sphere"))
                addObject(ObjectType::Sphere);
            if (ImGui::MenuItem("Plane"))
                addObject(ObjectType::Plane);
            if (ImGui::MenuItem("Cylinder"))
                addObject(ObjectType::Cylinder);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("3D Model...", nullptr, false,
                            !m_runtimeSession.IsPlaying() && !m_importDialog.IsOpen()))
            QueueFileDialog(FileDialogPurpose::ImportFbx);
        ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }

    ImGui::TextWrapped("Right-click to add an object");
    ImGui::TextWrapped("Ctrl/Shift-click to select multiple");
    ImGui::Separator();
    // One row per Library master here: the first instance (in scene
    // order) stands for the group and carries the copy count; later
    // copies are not listed separately in Objects (they stay in the
    // scene, selectable in the viewport, and counted in the Library).
    std::unordered_map<std::uint64_t, std::uint64_t> masterRepresentative;
    for (const SceneObject& entry : scene.Objects()) {
        if (entry.runtimeDead)
            continue; // deleted runtime instance: no row
        if (entry.templateId != 0)
            masterRepresentative.try_emplace(entry.templateId, entry.id);
    }
    const auto drawTree = [this, &scene, &masterRepresentative](auto&& self,
                                                                const std::uint64_t parentId,
                                         const int depth,
                                         std::unordered_set<std::uint64_t>& visited) -> void {
        for (const SceneObject& object : scene.Objects()) {
            if (object.runtimeDead)
                continue; // deleted runtime instance: no row
            if (object.parentId != parentId || !visited.insert(object.id).second)
                continue;
            const bool selected = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), object.id) !=
                m_selectedObjectIds.end() || object.id == m_selectedObjectId;
            if (object.templateId != 0) {
                const auto representative = masterRepresentative.find(object.templateId);
                if (representative != masterRepresentative.end() &&
                    representative->second != object.id) {
                    // Later copy of a master: no row of its own here, but
                    // keep any children visible at this level.
                    self(self, object.id, depth, visited);
                    continue;
                }
            }
            if (object.type == ObjectType::DirectionalLight &&
                !kShowDirectionalLightsInObjectList) {
                // Hidden by the toggle above; keep any children visible.
                self(self, object.id, depth, visited);
                continue;
            }
            ImGui::PushID(static_cast<int>(object.id & 0x7fffffff));
            ImGui::Indent(14.0F * static_cast<float>(depth));
            if (ImGui::Selectable(object.name.c_str(), selected)) {
                if (ImGui::GetIO().KeyCtrl) {
                    const auto it = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), object.id);
                    if (it == m_selectedObjectIds.end()) {
                        m_selectedObjectIds.push_back(object.id);
                        m_selectedObjectId = object.id;
                    } else {
                        m_selectedObjectIds.erase(it);
                        if (m_selectedObjectId == object.id)
                            m_selectedObjectId = m_selectedObjectIds.empty() ? 0 : m_selectedObjectIds.back();
                    }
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
                    m_selectedObjectId = object.id;
                    m_selectedObjectIds = {object.id};
                }
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                Vec3 boundsCenter{};
                float boundsRadius = 0.5F;
                if (WorldBounds(object, MakeBoundsProvider(), boundsCenter, boundsRadius))
                    m_camera.Focus(boundsCenter, boundsRadius);
                else
                    m_camera.Focus(object.transform.position, 0.5F);
            }
            if (object.templateId != 0) {
                // Show how many copies this master has, right-aligned on
                // the row, so linked instances read as copies of one
                // original instead of unrelated objects.
                const std::size_t instanceCount = static_cast<std::size_t>(std::count_if(
                    scene.Objects().begin(), scene.Objects().end(),
                    [&object](const SceneObject& entry) {
                        return entry.templateId == object.templateId;
                    }));
                const std::string countText = "(" + std::to_string(instanceCount) + ")";
                const float countWidth = ImGui::CalcTextSize(countText.c_str()).x;
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - countWidth - 4.0F);
                ImGui::TextUnformatted(countText.c_str());
                if (ImGui::IsItemHovered()) {
                    std::string tip = "Library instance (" +
                        std::to_string(instanceCount) + " copies)";
                    if (const ObjectTemplate* master =
                            scene.FindTemplate(object.templateId);
                        master != nullptr && !master->name.empty())
                        tip = "Instance of '" + master->name + "' (" +
                            std::to_string(instanceCount) + " copies)";
                    ImGui::SetTooltip("%s", tip.c_str());
                }
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("EG_SCENE_OBJECT", &object.id, sizeof(object.id));
                ImGui::TextUnformatted(object.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_SCENE_OBJECT");
                    payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto childId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    if (scene.SetParent(childId, object.id))
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    else
                        SetStatus("Cannot parent an object to itself or one of its descendants");
                } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                           payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t id = scene.Instantiate(templateId);
                    if (id != 0) {
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        m_selectedObjectId = id;
                        m_selectedObjectIds = {id};
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::Unindent(14.0F * static_cast<float>(depth));
            ImGui::PopID();
            self(self, object.id, depth + 1, visited);
        }
    };
    std::unordered_set<std::uint64_t> visited;
    drawTree(drawTree, 0, 0, visited);
    ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Library")) {
        ImGui::TextUnformatted("Masters");
        ImGui::Separator();
        for (std::size_t index = 0; index < scene.Templates().size();) {
            const ObjectTemplate item = scene.Templates()[index];
            const std::size_t instanceCount = static_cast<std::size_t>(std::count_if(
                scene.Objects().begin(), scene.Objects().end(), [&item](const SceneObject& object) {
                    return object.templateId == item.id;
                }));
            ImGui::PushID(static_cast<int>(item.id & 0x7fffffff));
            const std::string label = item.name + "  (" + std::to_string(instanceCount) + ")";
            const bool activated = ImGui::Selectable(label.c_str());
            if (activated && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t id = scene.Instantiate(item.id);
                if (id != 0) {
                    if (!m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                }
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropSource()) {
                const std::uint64_t templateId = item.id;
                ImGui::SetDragDropPayload("EG_LIBRARY_TEMPLATE", &templateId,
                                          sizeof(templateId));
                ImGui::TextUnformatted(item.name.c_str());
                ImGui::EndDragDropSource();
            }
            bool removeTemplate = false;
            const std::string popupId = "LibraryTemplateContext" + std::to_string(item.id);
            if (ImGui::BeginPopupContextItem(popupId.c_str(), ImGuiPopupFlags_MouseButtonRight)) {
                if (ImGui::MenuItem("Add to Scene")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t id = scene.Instantiate(item.id);
                    if (id != 0) {
                        if (!m_runtimeSession.IsPlaying())
                            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        m_selectedObjectId = id;
                        m_selectedObjectIds = {id};
                    }
                }
                if (ImGui::MenuItem("Remove from Library", nullptr, false,
                                    instanceCount == 0))
                    removeTemplate = true;
                ImGui::EndPopup();
            }
            ImGui::PopID();
            // Individual copies are listed here in the Library (unlike
            // the Objects tab, which aggregates them into one row per
            // master). Clicking a copy selects it; double-click focuses.
            for (const SceneObject& instance : scene.Objects()) {
                if (instance.templateId != item.id) continue;
                ImGui::PushID(
                    static_cast<int>((instance.id ^ 0x40000000ULL) & 0x7fffffffULL));
                ImGui::Indent(14.0F);
                const bool instanceSelected =
                    std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(),
                              instance.id) != m_selectedObjectIds.end() ||
                    instance.id == m_selectedObjectId;
                if (ImGui::Selectable(instance.name.c_str(), instanceSelected)) {
                    m_selectedObjectId = instance.id;
                    m_selectedObjectIds = {instance.id};
                }
                if (ImGui::IsItemHovered() &&
                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.5F;
                    if (WorldBounds(instance, MakeBoundsProvider(), boundsCenter,
                                    boundsRadius))
                        m_camera.Focus(boundsCenter, boundsRadius);
                    else
                        m_camera.Focus(instance.transform.position, 0.5F);
                }
                const std::string countText =
                    "(" + std::to_string(instanceCount) + ")";
                const float countWidth = ImGui::CalcTextSize(countText.c_str()).x;
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - countWidth - 4.0F);
                ImGui::TextUnformatted(countText.c_str());
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Instance of '%s' (%zu copies)",
                                      item.name.c_str(), instanceCount);
                ImGui::Unindent(14.0F);
                ImGui::PopID();
            }
            if (removeTemplate) {
                scene.Templates().erase(scene.Templates().begin() +
                                        static_cast<std::ptrdiff_t>(index));
                // Masters stay append-only while undo snapshots exist: restoring
                // a snapshot could resurrect instances of the removed master.
                // Removal is therefore not undoable and clears history (as load does).
                m_history.Clear();
                m_propertyEditActive = false;
                continue;
            }
            ++index;
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

void EditorPanels::SwitchCenterView(const CenterView view)
{
    if (m_centerView == view)
        return;
    m_centerView = view;
    if (view == CenterView::Events) {
        // Drop viewport drag state and any latched keys; camera, selection
        // and gizmo mode stay.
        m_boxSelecting = false;
        m_boxSelectionAdditive = false;
        m_gizmoWasUsing = false;
        m_inputLatch.ReleaseAll();
    }
}

void EditorPanels::DrawEventSheet(Scene& scene)
{
    ImGui::BeginChild("EventSheetPanel", ImVec2(0.0F, 0.0F));
    const bool readOnly = m_runtimeSession.IsPlaying();
    if (readOnly)
        ImGui::TextDisabled("Event sheet is read-only while playing");
    if (scene.Events().events.empty()) {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const char* label = "Add your first event";
        const ImVec2 labelSize = ImGui::CalcTextSize(label);
        ImGui::SetCursorPos(ImVec2((available.x - labelSize.x) * 0.5F,
                                  (available.y - labelSize.y) * 0.5F));
        ImGui::BeginDisabled(readOnly);
        if (ImGui::Button(label)) {
            const EventSheet before = scene.Events();
            scene.Events().AddEvent();
            m_history.PushEventSheetEdit(before, scene.Events());
        }
        ImGui::EndDisabled();
    } else {
        EventSheetPanelContext context;
        context.readOnly = readOnly;
        if (m_hasProject) {
            bool unchanged = m_projectSceneNames.size() == m_project.scenes.size();
            for (std::size_t index = 0; unchanged && index < m_project.scenes.size(); ++index)
                unchanged = m_projectSceneNames[index] == m_project.scenes[index].name;
            if (!unchanged) {
                m_projectSceneNames.clear();
                m_projectSceneNames.reserve(m_project.scenes.size());
                for (const eg::ProjectScene& projectScene : m_project.scenes)
                    m_projectSceneNames.push_back(projectScene.name);
            }
        } else if (!m_projectSceneNames.empty()) {
            m_projectSceneNames.clear();
        }
        context.sceneNames =
            m_projectSceneNames.empty() ? nullptr : &m_projectSceneNames;
        context.firedEvents = PlayRuntime() != nullptr
            ? &PlayRuntime()->FiredEvents()
            : nullptr;
        context.sceneOrigin = m_hasProject
            ? eg::PathToUtf8(m_project.rootPath) + "|" + CurrentSceneName()
            : "unsaved:" + CurrentSceneName();
        if (m_pendingEventTexturePath)
            context.browsedTexturePath = &*m_pendingEventTexturePath;
        const EventSheetPanelOutput output = m_eventSheetPanel.Draw(scene, context);
        m_pendingEventTexturePath.reset();
        if (!output.statusMessage.empty())
            SetStatus(output.statusMessage);
        if (output.textureBrowseRequested)
            QueueFileDialog(FileDialogPurpose::EventTexturePath);
        if (output.changed)
            m_history.PushEventSheetEdit(output.before, output.after);
    }
    ImGui::EndChild();
}

void EditorPanels::DrawProperties(Scene& scene, eg::render::IRenderer& renderer)
{
    bool editActivated = false;
    bool editCommitted = false;
    ImGui::BeginChild("PropertiesPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);

    SceneObject* object = scene.FindObject(m_selectedObjectId);
    if (object == nullptr) {
        ImGui::TextUnformatted("Properties");
        ImGui::Separator();
        ImGui::TextDisabled("Select an object to edit its properties.");
        ImGui::EndChild();
        return;
    }

    const SceneObject frameBefore = *object;
    ImGui::TextUnformatted("Properties");
    ImGui::Separator();
    char name[256]{};
    const auto nameLength = object->name.size() < sizeof(name) - 1 ? object->name.size() : sizeof(name) - 1;
    object->name.copy(name, nameLength);
    if (ImGui::InputText("Name", name, sizeof(name)))
        object->name = name;
    editActivated |= ImGui::IsItemActivated();
    editCommitted |= ImGui::IsItemDeactivatedAfterEdit();

    if (object->type == ObjectType::Model) {
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying() || m_importDialog.IsOpen());
        if (ImGui::Button("Edit Object")) {
            const SceneObject dialogObject = *object;
            m_importDialog.BeginEdit(dialogObject, ResolveModelPath(dialogObject));
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
            m_runtimeSession.IsPlaying())
            ImGui::SetTooltip("Cannot edit objects while playing");
    }

    // Library master actions: instances created from the Library carry
    // the master's settings, so save this object's edited settings back
    // to its master (or create a master from this object) for future
    // copies to match the original.
    if (!m_runtimeSession.IsPlaying() &&
        object->type != ObjectType::DirectionalLight) {
        if (object->templateId != 0 &&
            scene.FindTemplate(object->templateId) != nullptr) {
            if (ImGui::Button("Update Library Master")) {
                if (scene.UpdateTemplateFromObject(object->id)) {
                    // Masters are append-only for undo (snapshots restore
                    // objects and hemisphere lights, not templates),
                    // matching Library removal.
                    m_history.Clear();
                    m_propertyEditActive = false;
                    m_propertyEditObjectId = 0;
                    SetStatus("Updated library master from '" + object->name + "'");
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Apply this object's material, rotation and size "
                                  "to its Library master and copies (material "
                                  "edits also sync automatically; rotation and "
                                  "size only sync from here)");
        } else if (object->templateId == 0) {
            if (ImGui::Button("Add to Library")) {
                const SceneObject before = *object;
                object->templateId = scene.FindOrCreateTemplate(*object);
                if (object->templateId != 0) {
                    m_history.PushObjectEdit(before, *object);
                    SetStatus("Added '" + object->name + "' to the Library");
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Create a Library master from this object's "
                                  "current settings");
        }
    }

    ImGui::SeparatorText("Transform");
    if (ImGui::BeginTable("TransformFields", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 72.0F);
        ImGui::TableSetupColumn("Values");
        float position[] = {object->transform.position.x, object->transform.position.y,
                            object->transform.position.z};
        if (DrawVec3("Position", position, editActivated, editCommitted))
            object->transform.position = {position[0], position[1], position[2]};

        float rotation[] = {object->transform.rotation.x, object->transform.rotation.y,
                            object->transform.rotation.z};
        if (DrawVec3("Rotation", rotation, editActivated, editCommitted))
            object->transform.rotation = {rotation[0], rotation[1], rotation[2]};

        if (object->type != ObjectType::DirectionalLight) {
            float scale[] = {object->transform.scale.x, object->transform.scale.y,
                             object->transform.scale.z};
            if (DrawVec3("Size", scale, editActivated, editCommitted))
                object->transform.scale = {scale[0], scale[1], scale[2]};
        }
        ImGui::EndTable();
    }
    if (editCommitted && m_runtimeSession.IsPlaying())
        if (eg::EventRuntime* playRuntime = PlayRuntime())
            playRuntime->InvalidateTransforms();
    if (object->type != ObjectType::DirectionalLight) {
        ImGui::Checkbox("Cast Shadow", &object->castShadow);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Casts shadows from directional lights");
        ImGui::Checkbox("Receive Shadow", &object->receiveShadow);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Receives shadows on this object's surfaces");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, 4.0F));
    if (object->type != ObjectType::DirectionalLight)
        ImGui::SeparatorText("Material");
    bool clearedTexture = false;
    // Place controls after a fixed label column measured from the row's own
    // start (including the TreeNode indent inside open groups). A fixed
    // absolute SameLine(92) ignored that indent, so long labels inside
    // groups ("Detail Albedo", "Normal Strength", ...) overlapped the
    // control that followed them at narrow panel widths.
    const auto alignControlsAfterLabel = [&](const float rowStartX, const float totalAvail,
                                             const char* displayLabel) {
        const float labelWidth = ImGui::CalcTextSize(displayLabel).x;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float columnWidth = (std::min)(110.0F, (std::max)(totalAvail * 0.45F, 72.0F));
        // Never let the column be narrower than the label itself (up to
        // 55% of the row), so no label can run under its control.
        columnWidth = (std::max)(
            columnWidth,
            (std::min)(labelWidth + spacing, (std::max)(totalAvail * 0.55F, 72.0F)));
        ImGui::SameLine();
        ImGui::SetCursorPosX(rowStartX + columnWidth);
    };
    const auto textureSlot = [this, object, &clearedTexture, &renderer,
                              &alignControlsAfterLabel](
                                 const char* label, const char* id, std::string& path,
                                 const FileDialogPurpose purpose, const int slotIndex,
                                 const std::string& sourceFile, const bool srgb,
                                 const char* tip = nullptr) {
        ImGui::PushID(id);
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        alignControlsAfterLabel(rowStartX, totalAvail, label);
        // Responsive row: budget the filename text from the actually
        // available panel width so it truncates instead of overlapping
        // the buttons, which stay anchored to the right edge at any
        // panel width / screen resolution.
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float framePaddingX2 = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float replaceWidth = ImGui::CalcTextSize("...").x + framePaddingX2;
        const float removeWidth =
            path.empty() ? 0.0F
                         : ImGui::CalcTextSize("X").x + framePaddingX2 + itemSpacing;
        const float buttonsWidth = replaceWidth + removeWidth;
        // Small thumbnail preview (loaded once per path/color space and held
        // in the editor-lifetime cache; failures cache as invalid).
        eg::render::NativeTextureViewHandle thumbnailView = nullptr;
        float thumbnailWidth = 0.0F;
        if (!path.empty()) {
            const std::string thumbKey = path + (srgb ? "#srgb" : "#linear");
            auto found = m_textureThumbnails.find(thumbKey);
            if (found == m_textureThumbnails.end()) {
                eg::render::TextureHandle handle = eg::render::InvalidTextureHandle;
                std::filesystem::path texPath = Utf8Path(path);
                if (texPath.is_relative() && !sourceFile.empty())
                    texPath = Utf8Path(sourceFile).parent_path() / texPath;
                else if (texPath.is_relative()) {
                    const std::filesystem::path sceneDir = CurrentSceneDirectory();
                    if (!sceneDir.empty()) texPath = sceneDir / texPath;
                }
                eg::ImageData image;
                std::string loadError;
                if (eg::LoadImage(texPath, image, &loadError))
                    handle = renderer.UploadTexture(thumbKey, image, srgb);
                found = m_textureThumbnails.emplace(thumbKey, handle).first;
            }
            if (found->second != eg::render::InvalidTextureHandle) {
                thumbnailView = renderer.TextureView(found->second);
                if (thumbnailView != nullptr) thumbnailWidth = 20.0F + itemSpacing;
            }
        }
        const std::size_t separator = path.find_last_of("/\\");
        std::string display = path.empty()
                                  ? "None"
                                  : path.substr(separator == std::string::npos
                                                    ? 0
                                                    : separator + 1);
        const float textBudget =
            (std::max)(availableWidth - buttonsWidth - thumbnailWidth - itemSpacing, 10.0F);
        bool truncated = false;
        while (display.size() > 3 &&
               ImGui::CalcTextSize((".." + display).c_str()).x > textBudget) {
            display.erase(0, 1);
            truncated = true;
        }
        if (truncated) display = ".." + display;
        if (ImGui::CalcTextSize(display.c_str()).x > textBudget) display = "..";
        ImGui::TextDisabled("%s", display.c_str());
        if (!path.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - buttonsWidth -
                             thumbnailWidth);
        if (thumbnailView != nullptr) {
            ImGui::Image(reinterpret_cast<ImTextureID>(thumbnailView), ImVec2(20.0F, 20.0F));
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(purpose);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replace texture");
        if (!path.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                path.clear();
                clearedTexture = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove texture");
        }
        ImGui::PopID();
    };
    // Compact row: fixed label column | slider | numeric box
    // (value shown once). Widths are budgeted from the available panel
    // width so nothing clips at any panel size or resolution.
    const auto sliderNumeric = [&](const char* label, float& value, const float minimum = 0.0F,
                                   const float maximum = 1.0F, const char* tip = nullptr) {
        ImGui::PushID(label);
        const std::string displayLabel =
            std::string(label).substr(0, std::string(label).find("##"));
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(displayLabel.c_str());
        bool hovered = ImGui::IsItemHovered();
        alignControlsAfterLabel(rowStartX, totalAvail, displayLabel.c_str());
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        float inputWidth = (std::min)(availableWidth * 0.34F, 76.0F);
        float sliderWidth = availableWidth - inputWidth - itemSpacing;
        if (sliderWidth < 40.0F) {
            sliderWidth = 40.0F;
            inputWidth = (std::max)(availableWidth - sliderWidth - itemSpacing, 24.0F);
        }
        ImGui::SetNextItemWidth(sliderWidth);
        // Blank format: the numeric box beside the slider shows the value.
        ImGui::SliderFloat("##slider", &value, minimum, maximum, " ");
        hovered |= ImGui::IsItemHovered();
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputFloat("##num", &value, 0.0F, 0.0F, "%.2f");
        hovered |= ImGui::IsItemHovered();
        value = (std::clamp)(value, minimum, maximum);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (tip != nullptr && hovered) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Slider + numeric + texture browse/clear buttons on one row (used for
    // Metallic/Roughness so the scalar and its map live together, once).
    const auto sliderTextureRow = [&](const char* label, float& value, std::string& mapPath,
                                      const FileDialogPurpose purpose, const int slotIndex,
                                      const std::string& sourceFile,
                                      const bool slotDisabled, const char* tip = nullptr) {
        (void)sourceFile;
        ImGui::PushID(label);
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        bool hovered = ImGui::IsItemHovered();
        alignControlsAfterLabel(rowStartX, totalAvail, label);
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float framePaddingX2 = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float replaceWidth = ImGui::CalcTextSize("...").x + framePaddingX2;
        const float removeWidth =
            mapPath.empty() ? 0.0F
                            : ImGui::CalcTextSize("X").x + framePaddingX2 + itemSpacing;
        const float buttonsWidth = replaceWidth + removeWidth;
        const float controlsWidth =
            (std::max)(availableWidth - buttonsWidth - itemSpacing, 30.0F);
        float inputWidth = (std::min)(controlsWidth * 0.34F, 76.0F);
        float sliderWidth = controlsWidth - inputWidth - itemSpacing;
        if (sliderWidth < 36.0F) {
            sliderWidth = 36.0F;
            inputWidth = (std::max)(controlsWidth - sliderWidth - itemSpacing, 24.0F);
        }
        ImGui::SetNextItemWidth(sliderWidth);
        // Blank format: the numeric box beside the slider shows the value.
        ImGui::SliderFloat("##slider", &value, 0.0F, 1.0F, " ");
        hovered |= ImGui::IsItemHovered();
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputFloat("##num", &value, 0.0F, 0.0F, "%.2f");
        hovered |= ImGui::IsItemHovered();
        value = (std::clamp)(value, 0.0F, 1.0F);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - buttonsWidth);
        if (slotDisabled) ImGui::BeginDisabled(true);
        if (ImGui::SmallButton("...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(purpose);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", slotDisabled ? "Using ORM" : "Replace texture");
        if (!mapPath.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                mapPath.clear();
                clearedTexture = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", slotDisabled ? "Using ORM" : "Remove texture");
        }
        if (slotDisabled) ImGui::EndDisabled();
        if (tip != nullptr && hovered) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Tracked-control helpers: every widget feeds the same
    // activation/commit history plumbing as the transform fields.
    const auto trackEdit = [&]() {
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
    };
    const auto numericField = [&](const char* label, float& value, const float step,
                                  const float minimum, const float maximum,
                                  const char* format = "%.3f", const char* tip = nullptr) {
        NumericFloat(label, value, step, minimum, maximum, format);
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto colorField = [&](const char* label, Vec3& color, const char* tip = nullptr) {
        float values[] = {color.x, color.y, color.z};
        if (ImGui::ColorEdit3(label, values)) color = {values[0], values[1], values[2]};
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto checkboxTracked = [&](const char* label, bool& value,
                                     const char* tip = nullptr) {
        ImGui::Checkbox(label, &value);
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto comboEnum = [&](const char* label, int& value, const char* const* items,
                               const int count, const char* tip = nullptr) {
        ImGui::PushID(label);
        const float width = (std::max)(ImGui::GetContentRegionAvail().x * 0.55F, 60.0F);
        ImGui::SetNextItemWidth(width);
        const char* preview = value >= 0 && value < count ? items[value] : "?";
        if (ImGui::BeginCombo(label, preview)) {
            for (int index = 0; index < count; ++index) {
                if (ImGui::Selectable(items[index], index == value)) value = index;
            }
            ImGui::EndCombo();
        }
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Collapsible material group with a Reset button (restores the group's
    // fields to Material defaults, one undo step via clearedTexture) and a
    // colored dot when the group holds non-default/active values. Uses
    // TreeNodeEx (not the full-width CollapsingHeader) so the Reset button
    // keeps its own hit area beside the header. Open state persists per
    // session through ImGui's tree storage.
    const auto groupSection = [&](const char* title, const bool active, auto&& resetFn,
                                  auto&& contentFn) {
        ImGui::PushID(title);
        const float avail = ImGui::GetContentRegionAvail().x;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float resetWidth =
            ImGui::CalcTextSize("Reset").x + ImGui::GetStyle().FramePadding.x * 2.0F;
        const float dotWidth = active ? 14.0F : 0.0F;
        ImGui::SetNextItemWidth(
            (std::max)(avail - resetWidth - dotWidth - spacing * 2.0F, 10.0F));
        const bool open = ImGui::TreeNodeEx(title, ImGuiTreeNodeFlags_None);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset")) {
            resetFn();
            clearedTexture = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Restore group defaults");
        if (active) {
            ImGui::SameLine();
            const ImVec2 dotPos = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                {dotPos.x + 5.0F, dotPos.y + 8.0F}, 4.0F, IM_COL32(80, 180, 255, 255));
            ImGui::Dummy(ImVec2(10.0F, 16.0F));
        }
        if (open) {
            contentFn();
            ImGui::TreePop();
        }
        ImGui::PopID();
        return open;
    };
    const auto drawMaterial = [&](Material& material, const int slotIndex) {
        const Material defaults{};
        const bool separateMapsActive = !material.roughnessMap.empty() ||
            !material.metallicMap.empty() || !material.aoMap.empty();
        const bool usingOrm = !material.ormMap.empty() && !separateMapsActive;

        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Replace Material...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(FileDialogPurpose::ReplaceMaterial);
        }
        ImGui::EndDisabled();

        colorField("Base Color", material.baseColor, "Base albedo tint");
        {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Albedo", "albedo", material.albedoMap,
                        FileDialogPurpose::ReplaceAlbedoMap, slotIndex,
                        material.sourceFile, true, "Base color map (sRGB)");
            ImGui::EndDisabled();
        }
        // Main-map UV transform directly under the albedo slot: one shared
        // set (UvMain uniform) applied in the shader to the albedo image
        // itself and the other basic maps (normal, ORM/metallic/roughness/
        // AO, specular, clear-coat), so they stay registered with it.
        numericField("Tiling X", material.mainTilingU, 0.1F, -10000.0F, 10000.0F,
                     "%.3f", "Repeats of the main maps (incl. albedo) horizontally");
        numericField("Tiling Y", material.mainTilingV, 0.1F, -10000.0F, 10000.0F,
                     "%.3f", "Repeats of the main maps (incl. albedo) vertically");
        numericField("Offset X", material.mainOffsetU, 0.01F, -10000.0F, 10000.0F,
                     "%.3f", "Main map (incl. albedo) UV shift horizontally");
        numericField("Offset Y", material.mainOffsetV, 0.01F, -10000.0F, 10000.0F,
                     "%.3f", "Main map (incl. albedo) UV shift vertically");
        sliderTextureRow("Metallic", material.metallic, material.metallicMap,
                         FileDialogPurpose::ReplaceMetallicMap, slotIndex,
                         material.sourceFile, usingOrm,
                         "Metalness: 0 = dielectric, 1 = metal");
        sliderTextureRow("Roughness", material.roughness, material.roughnessMap,
                         FileDialogPurpose::ReplaceRoughnessMap, slotIndex,
                         material.sourceFile, usingOrm,
                         "Surface roughness: 0 = mirror, 1 = fully rough");
        {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Normal", "normal", material.normalMap,
                        FileDialogPurpose::ReplaceNormalMap, slotIndex,
                        material.sourceFile, false, "Tangent-space normal map");
            ImGui::EndDisabled();
        }
        sliderNumeric("Strength##normal", material.normalScale, 0.0F, 2.0F,
                      "Normal map strength");

        const bool surfaceActive = material.surfaceType != defaults.surfaceType ||
            material.renderFace != defaults.renderFace ||
            material.alphaCutoff != defaults.alphaCutoff ||
            material.opacity != defaults.opacity;
        groupSection("Surface", surfaceActive, [&] {
                material.surfaceType = defaults.surfaceType;
                material.renderFace = defaults.renderFace;
                material.alphaCutoff = defaults.alphaCutoff;
                material.opacity = defaults.opacity;
            }, [&] {
            static const char* surfaceItems[] = {"Opaque", "Cutout", "Fade", "Transparent"};
            int surfaceValue = static_cast<int>(material.surfaceType);
            comboEnum("Surface Type", surfaceValue, surfaceItems, 4,
                      "How transparency and depth are handled");
            material.surfaceType = static_cast<SurfaceType>(surfaceValue);
            if (material.surfaceType == SurfaceType::Cutout)
                sliderNumeric("Alpha Cutoff", material.alphaCutoff, 0.0F, 1.0F,
                              "Alpha below this is discarded");
            if (material.surfaceType != SurfaceType::Opaque)
                sliderNumeric("Opacity", material.opacity, 0.0F, 1.0F,
                              "Overall surface opacity");
            static const char* faceItems[] = {"Front", "Back", "Both"};
            int faceValue = static_cast<int>(material.renderFace);
            comboEnum("Render Face", faceValue, faceItems, 3, "Which faces are drawn");
            material.renderFace = static_cast<RenderFace>(faceValue);
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool mapsActive = !material.ormMap.empty() || !material.aoMap.empty() ||
            !material.heightMap.empty() || !material.emissiveMap.empty() ||
            material.occlusionStrength != defaults.occlusionStrength ||
            material.heightScale != defaults.heightScale ||
            material.aoChannel != defaults.aoChannel ||
            material.roughnessChannel != defaults.roughnessChannel ||
            material.metallicChannel != defaults.metallicChannel;
        groupSection("Maps", mapsActive, [&] {
                material.ormMap = defaults.ormMap;
                material.aoMap = defaults.aoMap;
                material.heightMap = defaults.heightMap;
                material.emissiveMap = defaults.emissiveMap;
                material.occlusionStrength = defaults.occlusionStrength;
                material.heightScale = defaults.heightScale;
                material.aoChannel = defaults.aoChannel;
                material.roughnessChannel = defaults.roughnessChannel;
                material.metallicChannel = defaults.metallicChannel;
            }, [&] {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("ORM", "orm", material.ormMap,
                        FileDialogPurpose::ReplaceOrmMap, slotIndex,
                        material.sourceFile, false,
                        "Packed AO / roughness / metallic map");
            ImGui::EndDisabled();
            if (usingOrm) ImGui::TextDisabled("Using ORM");
            if (usingOrm) ImGui::BeginDisabled(true);
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("AO", "ao", material.aoMap, FileDialogPurpose::ReplaceAoMap,
                        slotIndex, material.sourceFile, false, "Ambient occlusion map");
            ImGui::EndDisabled();
            if (usingOrm) ImGui::EndDisabled();
            sliderNumeric("AO Strength", material.occlusionStrength, 0.0F, 1.0F,
                          "How strongly occlusion darkens the surface");
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Height", "height", material.heightMap,
                        FileDialogPurpose::ReplaceHeightMap, slotIndex,
                        material.sourceFile, false, "Height map for parallax");
            ImGui::EndDisabled();
            sliderNumeric("Height Scale", material.heightScale, 0.0F, 1.0F,
                          "Parallax displacement strength");
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Emissive", "emissive", material.emissiveMap,
                        FileDialogPurpose::ReplaceEmissiveMap, slotIndex,
                        material.sourceFile, true, "Emission color map (sRGB)");
            ImGui::EndDisabled();
            if (!material.ormMap.empty() && !separateMapsActive) {
                static const char* channelItems[] = {"None", "R", "G", "B"};
                int aoValue = material.aoChannel + 1;
                comboEnum("AO Channel", aoValue, channelItems, 4,
                          "Which ORM channel holds occlusion");
                material.aoChannel = static_cast<std::int8_t>(aoValue - 1);
                int roughnessValue = material.roughnessChannel + 1;
                comboEnum("Roughness Channel", roughnessValue, channelItems, 4,
                          "Which ORM channel holds roughness");
                material.roughnessChannel = static_cast<std::int8_t>(roughnessValue - 1);
                int metallicValue = material.metallicChannel + 1;
                comboEnum("Metallic Channel", metallicValue, channelItems, 4,
                          "Which ORM channel holds metalness");
                material.metallicChannel = static_cast<std::int8_t>(metallicValue - 1);
            }
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool emissionActive = material.emissionEnabled &&
            (material.emissive.x + material.emissive.y + material.emissive.z > 0.0F ||
             !material.emissiveMap.empty() ||
             material.emissionIntensity != defaults.emissionIntensity);
        groupSection("Emission", emissionActive, [&] {
                material.emissionEnabled = defaults.emissionEnabled;
                material.emissive = defaults.emissive;
                material.emissionIntensity = defaults.emissionIntensity;
            }, [&] {
            checkboxTracked("Enabled##emission", material.emissionEnabled,
                            "Toggle emission");
            if (material.emissionEnabled) {
                colorField("Emission Color", material.emissive,
                           "Emitted color (HDR via intensity)");
                numericField("Intensity", material.emissionIntensity, 0.1F, 0.0F, 1000.0F,
                             "%.2f", "Emission brightness multiplier");
            }
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool uvActive = material.emissiveTilingU != defaults.emissiveTilingU ||
            material.emissiveTilingV != defaults.emissiveTilingV ||
            material.emissiveOffsetU != defaults.emissiveOffsetU ||
            material.emissiveOffsetV != defaults.emissiveOffsetV || material.triplanar;
        groupSection("UV", uvActive, [&] {
                material.emissiveTilingU = defaults.emissiveTilingU;
                material.emissiveTilingV = defaults.emissiveTilingV;
                material.emissiveOffsetU = defaults.emissiveOffsetU;
                material.emissiveOffsetV = defaults.emissiveOffsetV;
                material.triplanar = defaults.triplanar;
                material.triplanarSharpness = defaults.triplanarSharpness;
            }, [&] {
            // Main-map tiling/offset live in the main block with the basic
            // textures; this group keeps only emissive UV + triplanar.
            numericField("Emissive Tiling X", material.emissiveTilingU, 0.1F, -10000.0F,
                         10000.0F, "%.3f", "Repeats of the emissive map horizontally");
            numericField("Emissive Tiling Y", material.emissiveTilingV, 0.1F, -10000.0F,
                         10000.0F, "%.3f", "Repeats of the emissive map vertically");
            numericField("Emissive Offset X", material.emissiveOffsetU, 0.01F, -10000.0F,
                         10000.0F, "%.3f", "Emissive map UV shift horizontally");
            numericField("Emissive Offset Y", material.emissiveOffsetV, 0.01F, -10000.0F,
                         10000.0F, "%.3f", "Emissive map UV shift vertically");
            checkboxTracked("Triplanar", material.triplanar,
                            "Project maps along world axes (no seams)");
            if (material.triplanar)
                numericField("Blend Sharpness", material.triplanarSharpness, 0.25F, 0.0F, 64.0F,
                             "%.3f", "Triplanar blend sharpness");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool detailActive = !material.detailMaskMap.empty() ||
            !material.detailAlbedoMap.empty() || !material.detailNormalMap.empty() ||
            material.detailNormalScale != defaults.detailNormalScale ||
            material.detailTilingU != defaults.detailTilingU ||
            material.detailTilingV != defaults.detailTilingV ||
            material.detailOffsetU != defaults.detailOffsetU ||
            material.detailOffsetV != defaults.detailOffsetV;
        groupSection("Detail Maps", detailActive, [&] {
                material.detailMaskMap = defaults.detailMaskMap;
                material.detailAlbedoMap = defaults.detailAlbedoMap;
                material.detailNormalMap = defaults.detailNormalMap;
                material.detailNormalScale = defaults.detailNormalScale;
                material.detailTilingU = defaults.detailTilingU;
                material.detailTilingV = defaults.detailTilingV;
                material.detailOffsetU = defaults.detailOffsetU;
                material.detailOffsetV = defaults.detailOffsetV;
            }, [&] {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Detail Mask", "detailMask", material.detailMaskMap,
                        FileDialogPurpose::ReplaceDetailMaskMap, slotIndex,
                        material.sourceFile, false,
                        "White = show detail, black = hide");
            textureSlot("Detail Albedo", "detailAlbedo", material.detailAlbedoMap,
                        FileDialogPurpose::ReplaceDetailAlbedoMap, slotIndex,
                        material.sourceFile, true,
                        "Detail color multiplied over the base (x2, 0.5 = neutral)");
            textureSlot("Detail Normal", "detailNormal", material.detailNormalMap,
                        FileDialogPurpose::ReplaceDetailNormalMap, slotIndex,
                        material.sourceFile, false, "Fine surface detail normals");
            ImGui::EndDisabled();
            sliderNumeric("Normal Strength##detail", material.detailNormalScale, 0.0F, 2.0F,
                          "Detail normal strength");
            numericField("Tiling X", material.detailTilingU, 0.1F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map repeats horizontally");
            numericField("Tiling Y", material.detailTilingV, 0.1F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map repeats vertically");
            numericField("Offset X", material.detailOffsetU, 0.01F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map UV shift horizontally");
            numericField("Offset Y", material.detailOffsetV, 0.01F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map UV shift vertically");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool specularActive = material.workflow != defaults.workflow ||
            !material.specularMap.empty() ||
            !(material.specularColor == defaults.specularColor) ||
            material.ior != defaults.ior ||
            material.smoothnessSource != defaults.smoothnessSource ||
            material.invertSmoothness != defaults.invertSmoothness ||
            !material.specularHighlights || !material.environmentReflections;
        groupSection("Specular", specularActive, [&] {
                material.workflow = defaults.workflow;
                material.specularColor = defaults.specularColor;
                material.specularMap = defaults.specularMap;
                material.ior = defaults.ior;
                material.smoothnessSource = defaults.smoothnessSource;
                material.invertSmoothness = defaults.invertSmoothness;
                material.specularHighlights = defaults.specularHighlights;
                material.environmentReflections = defaults.environmentReflections;
            }, [&] {
            static const char* workflowItems[] = {"Metallic", "Specular"};
            int workflowValue = static_cast<int>(material.workflow);
            comboEnum("Workflow", workflowValue, workflowItems, 2,
                      "Metallic (metalness) or Specular (F0) workflow");
            material.workflow = static_cast<MaterialWorkflow>(workflowValue);
            if (material.workflow == MaterialWorkflow::Specular) {
                colorField("Specular Color", material.specularColor,
                           "Dielectric reflectance (F0)");
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                textureSlot("Specular", "specular", material.specularMap,
                            FileDialogPurpose::ReplaceSpecularMap, slotIndex,
                            material.sourceFile, false,
                            "F0 multiplier map (linear)");
                ImGui::EndDisabled();
            } else {
                numericField("IOR", material.ior, 0.01F, 1.0F, 4.0F, "%.2f",
                             "Index of refraction for dielectrics");
            }
            static const char* smoothnessItems[] = {"Roughness", "Metallic Alpha", "Albedo Alpha"};
            int smoothnessValue = static_cast<int>(material.smoothnessSource);
            comboEnum("Smoothness Source", smoothnessValue, smoothnessItems, 3,
                      "Which channel drives smoothness");
            material.smoothnessSource = static_cast<SmoothnessSource>(smoothnessValue);
            checkboxTracked("Invert Smoothness", material.invertSmoothness,
                            "Flip the smoothness value");
            checkboxTracked("Specular Highlights", material.specularHighlights,
                            "Enable direct specular highlights");
            checkboxTracked("Environment Reflections", material.environmentReflections,
                            "Enable environment specular reflections");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool layersActive = material.clearCoat > 0.0F ||
            material.anisotropy != 0.0F ||
            material.sheenColor.x + material.sheenColor.y + material.sheenColor.z > 0.0F ||
            material.transmission > 0.0F;
        groupSection("Advanced Layers", layersActive, [&] {
                material.clearCoat = defaults.clearCoat;
                material.clearCoatSmoothness = defaults.clearCoatSmoothness;
                material.clearCoatMaskMap = defaults.clearCoatMaskMap;
                material.clearCoatRoughnessMap = defaults.clearCoatRoughnessMap;
                material.anisotropy = defaults.anisotropy;
                material.anisotropyRotation = defaults.anisotropyRotation;
                material.sheenColor = defaults.sheenColor;
                material.sheenRoughness = defaults.sheenRoughness;
                material.transmission = defaults.transmission;
                material.thickness = defaults.thickness;
            }, [&] {
            // Each layer's enable state is derived from its amount/strength
            // so no extra serialized fields are needed; parameters appear
            // only while the layer is enabled.
            bool coatEnabled = material.clearCoat > 0.0F;
            checkboxTracked("Clear Coat", coatEnabled,
                            "Glossy clear-coat layer over the surface");
            if (!coatEnabled)
                material.clearCoat = 0.0F;
            else if (material.clearCoat <= 0.0F)
                material.clearCoat = 1.0F;
            if (coatEnabled) {
                sliderNumeric("Amount", material.clearCoat, 0.0F, 1.0F,
                              "Clear-coat coverage strength");
                sliderNumeric("Smoothness##coat", material.clearCoatSmoothness, 0.0F, 1.0F,
                              "Clear-coat smoothness (1 = mirror)");
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                textureSlot("Coat Mask", "coatMask", material.clearCoatMaskMap,
                            FileDialogPurpose::ReplaceClearCoatMaskMap, slotIndex,
                            material.sourceFile, false,
                            "White = coat visible, black = hidden");
                textureSlot("Coat Roughness", "coatRoughness", material.clearCoatRoughnessMap,
                            FileDialogPurpose::ReplaceClearCoatRoughnessMap, slotIndex,
                            material.sourceFile, false, "Clear-coat roughness map");
                ImGui::EndDisabled();
            }
            bool anisotropyEnabled = material.anisotropy != 0.0F;
            checkboxTracked("Anisotropy", anisotropyEnabled,
                            "Directional highlights (brushed metal)");
            if (!anisotropyEnabled)
                material.anisotropy = 0.0F;
            else if (material.anisotropy == 0.0F)
                material.anisotropy = 0.5F;
            if (anisotropyEnabled) {
                sliderNumeric("Strength", material.anisotropy, -1.0F, 1.0F,
                              "Anisotropic highlight stretch");
                numericField("Rotation", material.anisotropyRotation, 1.0F, -360.0F, 360.0F,
                             "%.1f", "Highlight direction in degrees");
            }
            bool sheenEnabled =
                material.sheenColor.x + material.sheenColor.y + material.sheenColor.z > 0.0F;
            checkboxTracked("Sheen", sheenEnabled, "Soft retro-reflective glow (cloth)");
            if (!sheenEnabled)
                material.sheenColor = {0.0F, 0.0F, 0.0F};
            else if (material.sheenColor.x + material.sheenColor.y +
                         material.sheenColor.z <=
                     0.0F)
                material.sheenColor = {0.5F, 0.5F, 0.5F};
            if (sheenEnabled) {
                colorField("Sheen Color", material.sheenColor, "Sheen tint");
                sliderNumeric("Roughness##sheen", material.sheenRoughness, 0.0F, 1.0F,
                              "Sheen falloff softness");
            }
            bool subsurfaceEnabled = material.transmission > 0.0F;
            checkboxTracked("Subsurface", subsurfaceEnabled,
                            "Light bleeding through thin surfaces");
            if (!subsurfaceEnabled)
                material.transmission = 0.0F;
            else if (material.transmission <= 0.0F)
                material.transmission = 0.5F;
            if (subsurfaceEnabled) {
                sliderNumeric("Transmission", material.transmission, 0.0F, 1.0F,
                              "How much light passes through");
                numericField("Thickness", material.thickness, 0.1F, 0.0F, 1000.0F, "%.2f",
                             "Surface thickness (attenuation)");
            }
        });
    };
    if (object->type == ObjectType::Model) {
        ImGui::TextWrapped("Model: %s", object->modelPath.c_str());
        ImGui::TextDisabled("Content hash: %llu",
                            static_cast<unsigned long long>(object->modelHash));
        if (object->materialSlots.empty())
            ImGui::TextDisabled("No material slots.");
        for (std::size_t slotIndex = 0; slotIndex < object->materialSlots.size();
             ++slotIndex) {
            ImGui::PushID(static_cast<int>(slotIndex));
            const std::string slotLabel = "Material " + std::to_string(slotIndex + 1);
            if (ImGui::CollapsingHeader(slotLabel.c_str(),
                                        ImGuiTreeNodeFlags_DefaultOpen))
                drawMaterial(object->materialSlots[slotIndex],
                             static_cast<int>(slotIndex));
            ImGui::PopID();
        }
    } else if (object->type != ObjectType::DirectionalLight) {
        drawMaterial(object->material, -1);
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    if (clearedTexture) {
        if (!m_runtimeSession.IsPlaying()) {
            m_history.PushObjectEdit(frameBefore, *object);
            scene.SyncTemplateMaterialFromObject(object->id);
        }
        editActivated = false;
        editCommitted = false;
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
    }
    if (editActivated && !m_propertyEditActive) {
        m_propertyEditBefore = frameBefore;
        m_propertyEditObjectId = frameBefore.id;
        m_propertyEditActive = true;
    }
    if (editCommitted) {
        if (!m_propertyEditActive) {
            m_propertyEditBefore = frameBefore;
            m_propertyEditObjectId = frameBefore.id;
        }
        if (!m_runtimeSession.IsPlaying() && m_propertyEditObjectId == object->id) {
            const bool materialChanged =
                !(m_propertyEditBefore.material == object->material) ||
                !(m_propertyEditBefore.materialSlots == object->materialSlots) ||
                m_propertyEditBefore.modelPath != object->modelPath ||
                m_propertyEditBefore.modelHash != object->modelHash;
            m_history.PushObjectEdit(std::move(m_propertyEditBefore), *object);
            if (materialChanged) {
                // Material edits to a linked instance update its master and
                // sibling copies. Transform edits (position, rotation,
                // scale) stay on this instance only; Update Library Master
                // publishes them explicitly.
                scene.SyncTemplateMaterialFromObject(object->id);
            }
        }
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
    }
}

} // namespace eg::editor
