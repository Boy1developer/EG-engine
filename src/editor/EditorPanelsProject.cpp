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

using detail::PathToUtf8;
using detail::RecentProjectsStoragePath;
using detail::UserConfigDirectory;
using detail::Utf8Path;

namespace {

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string_view text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        length);
    return wide;
}
#endif

bool HasProjectManifestExtension(const std::filesystem::path& path)
{
    std::string extension = PathToUtf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".egproj";
}

// Scene names may not start or end with whitespace (the manifest writer
// rejects them), so trim what the rename box returns before validating.
std::string TrimmedName(const std::string& text)
{
    const auto notSpace = [](const unsigned char c) { return std::isspace(c) == 0; };
    std::string trimmed = text;
    trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), notSpace));
    trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), notSpace).base(), trimmed.end());
    return trimmed;
}

} // namespace

void EditorPanels::ProcessProjectDialogResults(Scene& scene, eg::render::IRenderer& renderer,
                                               const std::uintptr_t ownerWindow)
{
    if (!m_projectDialogResult.has_value())
        return;
    FileDialogResult result = std::move(*m_projectDialogResult);
    m_projectDialogResult.reset();
    if (!result.path.has_value()) {
        if (result.purpose == FileDialogPurpose::SaveProjectFile) {
            if (m_saveDialogForSwitch) {
                m_saveDialogForSwitch = false;
                m_pendingSwitch.reset();
                m_switchDecision = SwitchDecision::Pending;
                m_unsavedPromptRequested = false;
                m_unsavedPromptShown = false;
                SetStatus("Save cancelled - switch cancelled");
            } else {
                SetStatus("Save cancelled");
            }
        }
        return;
    }
    switch (result.purpose) {
    case FileDialogPurpose::OpenProjectFile:
        StageOpenProject(*result.path, scene);
        break;
    case FileDialogPurpose::SaveProjectFile:
        FirstSaveToProjectFile(*result.path, scene, renderer, ownerWindow);
        break;
    case FileDialogPurpose::SaveAsFolder:
        PerformSaveAs(*result.path, scene, renderer, ownerWindow);
        break;
    default:
        break;
    }
}

void EditorPanels::ResolvePendingSwitch(Scene& scene, eg::render::IRenderer& renderer,
                                        const std::uintptr_t ownerWindow)
{
    if (!m_pendingSwitch.has_value() || m_switchDecision == SwitchDecision::Pending)
        return;
    const SwitchDecision decision = m_switchDecision;
    m_switchDecision = SwitchDecision::Pending;
    m_unsavedPromptRequested = false;
    m_unsavedPromptShown = false;
    if (decision == SwitchDecision::Cancel) {
        m_pendingSwitch.reset();
        SetStatus("Cancelled");
        return;
    }
    if (decision == SwitchDecision::Save) {
        if (!m_hasProject) {
            // First save: choose where the project lives, then resume the switch.
            m_saveDialogForSwitch = true;
            m_switchDecision = SwitchDecision::Pending;
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            return;
        }
        if (!SaveCurrentSceneAndProject(scene)) {
            // The save already reported why it failed; stay on the current scene.
            m_pendingSwitch.reset();
            return;
        }
    }
    if (decision == SwitchDecision::Discard)
        DiscardRecovery(CurrentRecoveryPath());
    PendingProjectSwitch pending = std::move(*m_pendingSwitch);
    m_pendingSwitch.reset();
    FinalizeSwitch(std::move(pending), scene, renderer, ownerWindow);
}

void EditorPanels::DrawUnsavedChangesPrompt()
{
    if (!m_pendingSwitch.has_value() || m_switchDecision != SwitchDecision::Pending)
        return;
    if (m_saveDialogForSwitch)
        return;
    if (!m_unsavedPromptRequested) {
        ImGui::OpenPopup("UnsavedChanges");
        m_unsavedPromptRequested = true;
    }
    if (ImGui::BeginPopupModal("UnsavedChanges", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        m_unsavedPromptShown = true;
        ImGui::TextUnformatted("Save changes to the current scene?");
        if (ImGui::Button("Save")) {
            m_switchDecision = SwitchDecision::Save;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard")) {
            m_switchDecision = SwitchDecision::Discard;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            m_switchDecision = SwitchDecision::Cancel;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else if (m_unsavedPromptShown) {
        // Popup dismissed without a button choice (Esc / close button).
        m_switchDecision = SwitchDecision::Cancel;
    }
}

std::filesystem::path EditorPanels::CurrentRecoveryPath() const
{
    if (m_hasProject && !m_project.rootPath.empty()) {
        std::string sceneName;
        if (m_currentSceneIndex < m_project.scenes.size())
            sceneName = m_project.scenes[m_currentSceneIndex].name;
        return RecoveryPath(m_project.rootPath, sceneName, UserConfigDirectory());
    }
    return RecoveryPath({}, {}, UserConfigDirectory());
}

void EditorPanels::CheckForRecovery()
{
    if (m_suppressRestorePrompt || m_restorePromptPending || m_pendingSwitch.has_value())
        return;
    const std::filesystem::path manifest =
        m_hasProject ? m_project.manifestPath : std::filesystem::path{};
    if (HasNewerRecovery(CurrentRecoveryPath(), manifest))
        m_restorePromptPending = true;
}

void EditorPanels::DrawRestorePrompt(Scene& scene)
{
    if (!m_restorePromptPending || m_pendingSwitch.has_value())
        return;
    if (!m_restorePromptRequested) {
        ImGui::OpenPopup("RestoreRecovery");
        m_restorePromptRequested = true;
    }
    if (ImGui::BeginPopupModal("RestoreRecovery", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        m_restorePromptShown = true;
        ImGui::TextUnformatted("Restore unsaved changes?");
        if (ImGui::Button("Restore")) {
            RestoreRecovery(scene);
            ImGui::CloseCurrentPopup();
            m_restorePromptPending = false;
            m_restorePromptRequested = false;
            m_restorePromptShown = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete")) {
            DiscardRecovery(CurrentRecoveryPath());
            ImGui::CloseCurrentPopup();
            m_restorePromptPending = false;
            m_restorePromptRequested = false;
            m_restorePromptShown = false;
        }
        ImGui::EndPopup();
    } else if (m_restorePromptShown) {
        // Dismissed without a choice: keep the file, stop asking this session.
        m_restorePromptPending = false;
        m_restorePromptRequested = false;
        m_restorePromptShown = false;
    }
}

void EditorPanels::RestoreRecovery(Scene& scene)
{
    Scene restored;
    std::string error;
    if (!LoadScene(CurrentRecoveryPath(), restored, &error)) {
        SetStatus("Could not restore unsaved changes: " + error);
        return;
    }
    if (m_runtimeSession.IsPlaying()) {
        m_runtimeSession.Stop();
        m_sceneRuntime.Stop();
        m_untitledPlayScene.reset();
        m_interpolator.Clear();
        m_inputLatch.ReleaseAll();
    }
    m_eventSheetPanel.Reset();
    m_dirtyCacheValid = false;
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
    m_history.Clear();
    scene = std::move(restored);
    // The saved baseline (m_savedScene) is intentionally left unchanged, so
    // the restored work shows as unsaved changes.
    SetStatus("Restored unsaved changes");
}

void EditorPanels::EmergencySave(const Scene& scene) noexcept
{
    try {
        const std::filesystem::path recovery = CurrentRecoveryPath();
        if (recovery.empty())
            return;
        std::filesystem::path crashPath = recovery;
        crashPath += ".crash";
        std::string error;
        if (!WriteRecovery(scene, crashPath, &error))
            return;
        std::error_code ec;
        std::filesystem::remove(recovery, ec);
        ec.clear();
        std::filesystem::rename(crashPath, recovery, ec);
    } catch (...) {
    }
}

bool EditorPanels::IsSceneDirty(const Scene& scene)
{
    if (!m_hasSavedScene)
        return false;
    // Serializing two scenes every frame is wasteful (it dominates frame
    // time on large scenes while the mouse merely moves). Recheck only
    // after real input - mouse releases, key edges, a widget deactivating -
    // which the policy defers by one frame because widgets apply their
    // edits later in this frame, or after structure/history changes.
    const ImGuiIO& io = ImGui::GetIO();
    bool inputEvent = false;
    for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
        inputEvent = inputEvent || io.MouseReleased[button];
    if (m_prevKeysDown.size() != static_cast<std::size_t>(ImGuiKey_NamedKey_COUNT))
        m_prevKeysDown.assign(static_cast<std::size_t>(ImGuiKey_NamedKey_COUNT), false);
    // Only named keys are valid for IsKeyDown (unnamed indices trip an ImGui
    // debug assertion; 0..511 are not keys).
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
        const std::size_t index = static_cast<std::size_t>(key - ImGuiKey_NamedKey_BEGIN);
        const bool downNow = ImGui::IsKeyDown(static_cast<ImGuiKey>(key));
        inputEvent = inputEvent || (downNow != static_cast<bool>(m_prevKeysDown[index]));
        m_prevKeysDown[index] = downNow;
    }
    const bool itemActiveNow = ImGui::IsAnyItemActive();
    inputEvent = inputEvent || (m_itemWasActive && !itemActiveNow);
    m_itemWasActive = itemActiveNow;
    const bool stateChanged = scene.StructureRevision() != m_dirtyCacheStructureRevision ||
        m_history.Generation() != m_dirtyCacheHistoryGeneration;
    if (m_dirtyCheckPolicy.Update(inputEvent, stateChanged, m_dirtyCacheValid)) {
        if (m_savedSceneText.empty() && !SerializeScene(m_savedScene, m_savedSceneText))
            return true;
        std::string current;
        if (!SerializeScene(scene, current))
            return true;
        m_dirtyCacheResult = current != m_savedSceneText;
        m_dirtyCacheValid = true;
        m_dirtyCacheStructureRevision = scene.StructureRevision();
        m_dirtyCacheHistoryGeneration = m_history.Generation();
    }
    return m_dirtyCacheResult;
}

void EditorPanels::NoteSceneSaved(const Scene& scene)
{
    m_savedScene = scene;
    m_hasSavedScene = true;
    m_savedSceneText.clear();
    m_dirtyCacheValid = false;
}

bool EditorPanels::SaveCurrentSceneAndProject(Scene& scene)
{
    if (!m_hasProject) {
        SetStatus("Choose where to save the project first.");
        return false;
    }
    if (m_currentSceneIndex >= m_project.scenes.size()) {
        SetStatus("No scene is open.");
        return false;
    }
    std::string document;
    std::string error;
    if (!SerializeScene(scene, document, &error)) {
        SetStatus(error);
        return false;
    }
    m_project.scenes[m_currentSceneIndex].document = std::move(document);
    m_project.activeScene = m_currentSceneIndex;
    m_project.modified = eg::CurrentUtcTimestamp();
    if (!SaveProject(m_project, &error)) {
        SetStatus(error);
        return false;
    }
    WriteCurrentProjectSettings();
    NoteSceneSaved(scene);
    DiscardRecovery(CurrentRecoveryPath());
    SetStatus("Saved project '" + m_project.DisplayName() + "'");
    return true;
}

void EditorPanels::RequestSwitch(PendingProjectSwitch&& pending, const Scene& scene)
{
    m_dirtyCacheValid = false;
    m_pendingSwitch = std::move(pending);
    m_switchDecision = IsSceneDirty(scene) ? SwitchDecision::Pending : SwitchDecision::Discard;
    m_unsavedPromptRequested = false;
    m_unsavedPromptShown = false;
}

void EditorPanels::RequestClose(const Scene& scene)
{
    if (m_pendingSwitch.has_value())
        return;
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::Quit;
    RequestSwitch(std::move(pending), scene);
}

bool EditorPanels::CloseApproved() const
{
    return m_closeApproved;
}

void EditorPanels::StageOpenProject(const std::filesystem::path& manifestPath, const Scene& scene)
{
    eg::Project project;
    std::string error;
    bool usedBackup = false;
    if (!LoadProjectWithRecovery(manifestPath, project, usedBackup, &error)) {
        SetStatus("Could not open project: " + error);
        return;
    }
    if (usedBackup) {
        SetStatus("The project file '" + PathToUtf8(manifestPath) +
                  "' is damaged; opened its backup instead.");
    }
    StageProjectOpen(std::move(project), scene);
}

void EditorPanels::StageProjectOpen(eg::Project&& project, const Scene& scene)
{
    // Editor settings are best-effort: a missing or unreadable
    // settings/editor.json must never block opening the project.
    eg::EditorSettings settings;
    std::string settingsError;
    const bool hasSettings = LoadEditorSettings(
        project.rootPath / "settings" / "editor.json", settings, &settingsError);

    if (project.scenes.empty()) {
        // A manifest without scenes still opens: start it with an empty one
        // so the editor has something to show and the next save keeps it.
        std::string document;
        std::string error;
        if (!SerializeScene(Scene{}, document, &error)) {
            SetStatus(error);
            return;
        }
        project.scenes.push_back({"Scene 1", std::move(document), {}});
        project.activeScene = 0;
        project.modified = eg::CurrentUtcTimestamp();
    }
    std::size_t index = project.activeScene < project.scenes.size() ? project.activeScene : 0;
    if (hasSettings) {
        std::string wanted = settings.lastSceneName;
        if (wanted.empty() && !settings.lastScene.empty())
            wanted = eg::PathToUtf8(Utf8Path(settings.lastScene).stem());
        for (std::size_t i = 0; i < project.scenes.size() && !wanted.empty(); ++i) {
            if (project.scenes[i].name == wanted) {
                index = i;
                break;
            }
        }
    }
    Scene loaded;
    std::string error;
    if (!DeserializeScene(project.scenes[index].document, loaded, &error)) {
        SetStatus("Could not load the project scene '" + project.scenes[index].name +
                  "': " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::OpenProject;
    pending.project = std::move(project);
    pending.scene = std::move(loaded);
    pending.sceneIndex = index;
    if (hasSettings)
        pending.editorSettings = std::move(settings);
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::StageProjectSceneSwitch(const std::size_t sceneIndex, const Scene& scene)
{
    if (!m_hasProject || sceneIndex >= m_project.scenes.size() ||
        sceneIndex == m_currentSceneIndex)
        return;
    Scene loaded;
    std::string error;
    if (!DeserializeScene(m_project.scenes[sceneIndex].document, loaded, &error)) {
        SetStatus("Could not load scene: " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::SwitchScene;
    pending.scene = std::move(loaded);
    pending.sceneIndex = sceneIndex;
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::FinalizeSwitch(PendingProjectSwitch&& pending, Scene& scene,
                                  eg::render::IRenderer& renderer,
                                  const std::uintptr_t ownerWindow)
{
    switch (pending.kind) {
    case PendingProjectSwitch::Kind::OpenProject:
        ApplyProjectSwitch(std::move(pending.project), std::move(pending.scene),
                           pending.sceneIndex, scene, renderer, ownerWindow,
                           pending.editorSettings);
        break;
    case PendingProjectSwitch::Kind::SwitchScene:
        // Use the live project: a "Save" decision may have rewritten it
        // after the switch was staged.
        ApplyProjectSwitch(m_project, std::move(pending.scene), pending.sceneIndex, scene,
                           renderer, ownerWindow, std::nullopt);
        break;
    case PendingProjectSwitch::Kind::NewProject: {
        // Drop the project association; the next Save asks where it lives.
        ResetSceneState(Scene{}, scene, renderer);
        m_project = {};
        m_hasProject = false;
        m_currentSceneIndex = 0;
        m_savedScene = Scene{};
        m_hasSavedScene = true;
        ImGui::GetIO().IniFilename = m_defaultIniPath.c_str();
        UpdateWindowTitle(ownerWindow, false);
        SetStatus("New project");
        break;
    }
    case PendingProjectSwitch::Kind::NewSceneInProject: {
        if (!m_hasProject)
            return;
        eg::Project project = m_project;
        std::string document;
        std::string error;
        if (!SerializeScene(Scene{}, document, &error)) {
            SetStatus(error);
            return;
        }
        ProjectScene entry;
        entry.name = NextSceneName();
        entry.document = std::move(document);
        project.scenes.push_back(std::move(entry));
        const std::size_t index = project.scenes.size() - 1;
        project.activeScene = index;
        project.modified = eg::CurrentUtcTimestamp();
        if (!SaveProject(project, &error)) {
            SetStatus("Could not save the project: " + error);
            return;
        }
        ApplyProjectSwitch(std::move(project), Scene{}, index, scene, renderer, ownerWindow,
                           std::nullopt);
        break;
    }
    case PendingProjectSwitch::Kind::Quit:
        m_closeApproved = true;
        break;
    }
}

void EditorPanels::ResetSceneState(Scene&& loadedScene, Scene& scene,
                                   eg::render::IRenderer& renderer)
{
    if (m_runtimeSession.IsPlaying()) {
        m_runtimeSession.Stop();
        m_sceneRuntime.Stop();
        m_untitledPlayScene.reset();
        m_interpolator.Clear();
        m_inputLatch.ReleaseAll();
    }
    m_eventSheetPanel.Reset();
    m_dirtyCacheValid = false;
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
    m_propertyEditActive = false;
    m_propertyEditObjectId = 0;
    m_history.Clear();
    m_modelCache.Clear(renderer);
    for (const auto& entry : m_textureThumbnails) {
        if (entry.second != eg::render::InvalidTextureHandle)
            renderer.ReleaseTexture(entry.second);
    }
    m_textureThumbnails.clear();
    m_reportedMissingModels.clear();
    scene = std::move(loadedScene);
}

void EditorPanels::SetProjectIniPath()
{
    std::error_code ec;
    std::filesystem::create_directories(m_project.rootPath / "settings", ec);
    m_projectIniPath = eg::PathToUtf8(m_project.rootPath / "settings" / "imgui.ini");
    ImGui::GetIO().IniFilename = m_projectIniPath.c_str();
}

void EditorPanels::ApplyProjectSwitch(
    eg::Project project, Scene&& loadedScene, const std::size_t sceneIndex, Scene& scene,
    eg::render::IRenderer& renderer, const std::uintptr_t ownerWindow,
    const std::optional<eg::EditorSettings>& editorSettings)
{
    WriteCurrentProjectSettings();
    ResetSceneState(std::move(loadedScene), scene, renderer);
    m_project = std::move(project);
    m_hasProject = true;
    m_currentSceneIndex = m_project.scenes.empty()
                              ? 0
                              : (std::min)(sceneIndex, m_project.scenes.size() - 1);
    m_project.activeScene = m_currentSceneIndex;
    NoteSceneSaved(scene);
    if (editorSettings.has_value())
        ApplyEditorSettings(*editorSettings);
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    // Persist lastScene for the scene we just opened, not the previous one.
    WriteCurrentProjectSettings();
    SetStatus("Opened project '" + m_project.DisplayName() + "'");
    CheckForRecovery();
}

void EditorPanels::FirstSaveToProjectFile(const std::filesystem::path& picked, Scene& scene,
                                          eg::render::IRenderer& renderer,
                                          const std::uintptr_t ownerWindow)
{
    std::filesystem::path manifest = picked;
    if (!HasProjectManifestExtension(manifest))
        manifest += ".egproj";
    const std::filesystem::path folder = manifest.parent_path();
    const auto cancelSaveDialogForSwitch = [&]() {
        m_saveDialogForSwitch = false;
        m_pendingSwitch.reset();
        m_switchDecision = SwitchDecision::Pending;
        m_unsavedPromptRequested = false;
        m_unsavedPromptShown = false;
    };
    std::string error;
    // The project folder keeps its assets beside the .egproj; make the
    // standard subfolders even when the scene references nothing yet.
    std::error_code folderError;
    std::filesystem::create_directories(folder / "assets" / "models", folderError);
    std::filesystem::create_directories(folder / "assets" / "materials", folderError);
    // Bring the models and textures the scene references beside the project.
    if (!eg::CopySceneAssetsToDirectory(scene, AssetBaseDirectory(), folder, &error)) {
        SetStatus(error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    std::string document;
    if (!eg::SerializeScene(scene, document, &error)) {
        SetStatus(error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    eg::Project created;
    created.rootPath = folder;
    created.manifestPath = manifest;
    created.name = eg::PathToUtf8(manifest.stem());
    created.engineVersion = std::string(eg::kEngineVersion);
    created.created = eg::CurrentUtcTimestamp();
    created.modified = created.created;
    created.activeScene = 0;
    created.scenes = {{"Scene 1", std::move(document), {}}};
    if (!eg::SaveProject(created, &error)) {
        SetStatus("Could not save the project: " + error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    m_project = std::move(created);
    m_hasProject = true;
    m_currentSceneIndex = 0;
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    NoteSceneSaved(scene);
    DiscardRecovery(RecoveryPath({}, {}, UserConfigDirectory()));
    DiscardRecovery(CurrentRecoveryPath());
    WriteCurrentProjectSettings();
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Saved project '" + m_project.DisplayName() + "'");
    if (m_saveDialogForSwitch) {
        m_saveDialogForSwitch = false;
        PendingProjectSwitch pending = std::move(*m_pendingSwitch);
        m_pendingSwitch.reset();
        m_switchDecision = SwitchDecision::Pending;
        m_unsavedPromptRequested = false;
        m_unsavedPromptShown = false;
        FinalizeSwitch(std::move(pending), scene, renderer, ownerWindow);
    }
}

void EditorPanels::SaveProjectStructure()
{
    if (!m_hasProject)
        return;
    m_project.activeScene = m_currentSceneIndex;
    m_project.modified = eg::CurrentUtcTimestamp();
    std::string error;
    if (!eg::SaveProject(m_project, &error)) {
        SetStatus("Could not save the project: " + error);
        return;
    }
    WriteCurrentProjectSettings();
}

std::string EditorPanels::CurrentSceneName() const
{
    if (m_hasProject && m_currentSceneIndex < m_project.scenes.size())
        return m_project.scenes[m_currentSceneIndex].name;
    return {};
}

std::string EditorPanels::NextSceneName() const
{
    for (int number = 1; number < 10000; ++number) {
        const std::string candidate = "Scene " + std::to_string(number);
        bool used = false;
        for (const ProjectScene& entry : m_project.scenes)
            used = used || entry.name == candidate;
        if (!used)
            return candidate;
    }
    return "Scene";
}

void EditorPanels::DrawSceneSwitcher(Scene& scene)
{
    ImGui::SetNextItemWidth(190.0F);
    const std::string preview = m_hasProject ? CurrentSceneName() : "Untitled";
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    if (ImGui::BeginCombo("##SceneBar", preview.c_str())) {
        if (m_hasProject) {
            for (std::size_t index = 0; index < m_project.scenes.size(); ++index) {
                ImGui::PushID(static_cast<int>(index));
                const bool selected = index == m_currentSceneIndex;
                if (ImGui::Selectable(m_project.scenes[index].name.c_str(), selected) &&
                    !selected)
                    StageProjectSceneSwitch(index, scene);
                if (ImGui::BeginPopupContextItem("##SceneContext")) {
                    if (ImGui::MenuItem("Rename")) {
                        m_renameSceneRequested = true;
                        m_renameSceneIndex = index;
                        m_renameSceneBuffer = m_project.scenes[index].name;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        } else {
            ImGui::TextDisabled("No project open");
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    const bool canMove = m_hasProject && !m_runtimeSession.IsPlaying();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove || m_currentSceneIndex == 0);
    if (ImGui::ArrowButton("##SceneUp", ImGuiDir_Up)) {
        std::swap(m_project.scenes[m_currentSceneIndex],
                  m_project.scenes[m_currentSceneIndex - 1]);
        --m_currentSceneIndex;
        SaveProjectStructure();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove || !m_hasProject ||
                         m_currentSceneIndex + 1 >= m_project.scenes.size());
    if (ImGui::ArrowButton("##SceneDown", ImGuiDir_Down)) {
        std::swap(m_project.scenes[m_currentSceneIndex],
                  m_project.scenes[m_currentSceneIndex + 1]);
        ++m_currentSceneIndex;
        SaveProjectStructure();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove);
    if (ImGui::Button("Rename")) {
        m_renameSceneRequested = true;
        m_renameSceneIndex = m_currentSceneIndex;
        m_renameSceneBuffer = CurrentSceneName();
    }
    ImGui::EndDisabled();
}

void EditorPanels::DrawSceneRenamePopup(Scene& scene)
{
    if (m_renameSceneRequested) {
        ImGui::OpenPopup("Rename Scene");
        m_renameSceneRequested = false;
    }
    if (!ImGui::BeginPopupModal("Rename Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    char buffer[256]{};
    std::snprintf(buffer, sizeof(buffer), "%s", m_renameSceneBuffer.c_str());
    ImGui::TextUnformatted("Scene name");
    ImGui::SetNextItemWidth(280.0F);
    if (ImGui::InputText("##SceneName", buffer, sizeof(buffer)))
        m_renameSceneBuffer = buffer;
    const std::string candidate = TrimmedName(m_renameSceneBuffer);
    bool duplicate = false;
    if (m_hasProject) {
        for (std::size_t index = 0; index < m_project.scenes.size(); ++index) {
            if (index != m_renameSceneIndex &&
                m_project.scenes[index].name == candidate)
                duplicate = true;
        }
    }
    const bool valid = !candidate.empty() && !duplicate;
    if (!valid) {
        ImGui::TextColored(ImVec4(1.0F, 0.4F, 0.4F, 1.0F),
                           duplicate ? "That name is already used."
                                     : "The name cannot be empty.");
    }
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Rename")) {
        if (m_hasProject && m_renameSceneIndex < m_project.scenes.size()) {
            const std::string oldName = m_project.scenes[m_renameSceneIndex].name;
            if (candidate != oldName) {
                // All or nothing: rewrite every document first, and only
                // commit (documents, name, live sheets) when all read back.
                std::vector<std::pair<std::size_t, std::string>> rewritten;
                std::size_t changed = 0;
                std::string error;
                bool ok = true;
                for (std::size_t index = 0; index < m_project.scenes.size() && ok; ++index) {
                    eg::Scene documentScene;
                    std::string readError;
                    if (!eg::DeserializeScene(m_project.scenes[index].document, documentScene,
                                              &readError)) {
                        ok = false;
                        error = readError;
                        break;
                    }
                    const std::size_t fields =
                        eg::RenameSceneReferences(documentScene.Events(), oldName, candidate);
                    if (fields > 0) {
                        std::string document;
                        std::string writeError;
                        if (!eg::SerializeScene(documentScene, document, &writeError)) {
                            ok = false;
                            error = writeError;
                            break;
                        }
                        rewritten.emplace_back(index, std::move(document));
                        changed += fields;
                    }
                }
                if (!ok) {
                    SetStatus("Rename failed: a scene document could not be processed (" +
                              error + "). Nothing was renamed.");
                } else {
                    for (const auto& entry : rewritten)
                        m_project.scenes[entry.first].document = entry.second;
                    m_project.scenes[m_renameSceneIndex].name = candidate;
                    changed += eg::RenameSceneReferences(scene.Events(), oldName, candidate);
                    changed +=
                        eg::RenameSceneReferences(m_savedScene.Events(), oldName, candidate);
                    if (changed > 0) {
                        // Undo must not bring the old name back.
                        m_savedSceneText.clear();
                        m_dirtyCacheValid = false;
                        m_history.Clear();
                    }
                    SaveProjectStructure();
                }
            }
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel"))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void EditorPanels::PerformSaveAs(const std::filesystem::path& folder, Scene& scene,
                                 eg::render::IRenderer& renderer,
                                 const std::uintptr_t ownerWindow)
{
    m_dirtyCacheValid = false;
    (void)renderer; // Relative references stay identical in the copy; caches remain valid.
    if (!m_hasProject) {
        // Nothing to copy yet: the first save asks for the project file.
        QueueFileDialog(FileDialogPurpose::SaveProjectFile);
        return;
    }
    const std::string folderName = eg::PathToUtf8(folder.filename());
    if (!eg::IsSafeProjectFileName(folderName)) {
        SetStatus("Folder name '" + folderName + "' is not a safe project name.");
        return;
    }
    if (IsSceneDirty(scene) && !SaveCurrentSceneAndProject(scene))
        return;

    std::string error;
    if (!CopyProjectFolder(m_project.rootPath, folder, &error)) {
        SetStatus("Save As failed: " + error);
        return;
    }
    const std::filesystem::path oldManifest = folder / m_project.manifestPath.filename();
    eg::Project copied;
    if (!LoadProject(oldManifest, copied, &error)) {
        SetStatus("Project copied but its manifest could not be read back: " + error);
        return;
    }
    copied.name = folderName;
    copied.manifestPath = folder / eg::Utf8Path(folderName + ".egproj");
    copied.modified = eg::CurrentUtcTimestamp();
    if (!SaveProject(copied, &error)) {
        SetStatus("Project copied but its manifest could not be updated: " + error);
        return;
    }
    std::error_code ec;
    std::filesystem::remove(oldManifest, ec);
    m_project = std::move(copied);
    m_currentSceneIndex = m_project.scenes.empty()
                              ? 0
                              : (std::min)(m_project.activeScene, m_project.scenes.size() - 1);
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Saved project copy to " + eg::PathToUtf8(folder));
}

void EditorPanels::UpdateWindowTitle(const std::uintptr_t ownerWindow, const bool dirty)
{
    std::string title =
        m_hasProject ? ("EG Engine - " + m_project.DisplayName()) : "EG Engine";
    title += " [";
    title += EG_ENGINE_BUILD_COMMIT;
    title += "]";
    if (dirty)
        title += " *";
    if (title == m_lastWindowTitle)
        return;
    m_lastWindowTitle = title;
#ifdef _WIN32
    SetWindowTextW(reinterpret_cast<HWND>(ownerWindow), Utf8ToWide(title).c_str());
#else
    (void)ownerWindow;
#endif
}

void EditorPanels::EnsureRecentProjectsLoaded()
{
    if (m_recentProjectsLoaded)
        return;
    const auto storage = RecentProjectsStoragePath();
    if (!storage.empty())
        m_recentProjects.Load(storage);
    m_recentProjectsLoaded = true;
}

} // namespace eg::editor
