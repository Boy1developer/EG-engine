#pragma once

#include <eg/engine/EditorSettings.hpp>
#include <eg/engine/Project.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/RuntimeSession.hpp>
#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/FrameTimeProfiler.hpp>
#include <eg/editor/ModelCache.hpp>
#include <eg/editor/ModelImportDialog.hpp>
#include <eg/editor/RecentProjects.hpp>
#include <eg/editor/RecentScenes.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace eg::editor {

struct GizmoSettings {
    float screenSize = 0.12F;
    float moveSnap = 0.5F;
    float rotateSnapDegrees = 15.0F;
    float scaleSnap = 0.1F;
};

enum class FileDialogPurpose {
    ImportFbx,
    ReplaceMaterial,
    ReplaceAlbedoMap,
    ReplaceNormalMap,
    ReplaceOrmMap,
    ReplaceRoughnessMap,
    ReplaceMetallicMap,
    ReplaceAoMap,
    ReplaceEmissiveMap,
    ReplaceHeightMap,
    ReplaceSpecularMap,
    ReplaceDetailMaskMap,
    ReplaceDetailAlbedoMap,
    ReplaceDetailNormalMap,
    ReplaceClearCoatMaskMap,
    ReplaceClearCoatRoughnessMap,
    ReplaceImportMaterial,
    NewProjectFolder,
    OpenProjectFile,
    SaveAsFolder,
    ConvertProjectFolder,
    SaveLooseScene,
};

struct FileDialogResult {
    FileDialogPurpose purpose = FileDialogPurpose::ImportFbx;
    std::optional<std::filesystem::path> path;
};

class EditorPanels {
public:
    void Draw(Scene& scene, SceneViewportRenderer& viewport, eg::render::IRenderer& renderer);
    void QueueFileDialog(FileDialogPurpose purpose);
    void ProcessPendingActions(std::uintptr_t ownerWindow, Scene& scene,
                               eg::render::IRenderer& renderer);
    std::optional<FileDialogResult> TakeFileDialogResult();
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }
    void AddRawMouseDelta(float deltaX, float deltaY);
    bool IsCameraCapturingMouse() const { return m_camera.IsFlying(); }

private:
    void DrawSceneToolbar(Scene& scene);
    void DrawObjectList(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                      eg::render::IRenderer& renderer);
    void DrawProperties(Scene& scene, eg::render::IRenderer& renderer);
    void DrawAddLightPopup(Scene& scene);
    void DrawHemisphereLightFields(HemisphereLight& light);
    void DrawDirectionalLightFields(DirectionalLight& light);
    void SetStatus(std::string message);
    void DrawConsole(float height);
    void ProcessOnePendingAction(std::uintptr_t ownerWindow);
    // A validated project/scene switch waiting for the unsaved-changes
    // decision (or ready to finalize on the next processed frame).
    struct PendingProjectSwitch {
        enum class Kind { OpenProject, NewProject, SwitchScene, NewSceneInProject, OpenLooseScene };
        Kind kind = Kind::OpenProject;
        eg::Project project{};
        Scene scene{};
        std::string sceneRelative;
        std::filesystem::path folder;
        std::uint64_t sceneVersion = 9;
        std::optional<eg::EditorSettings> editorSettings;
    };
    enum class SwitchDecision { Pending, Save, Discard, Cancel };

    void ProcessProjectDialogResults(Scene& scene, eg::render::IRenderer& renderer,
                                     std::uintptr_t ownerWindow);
    void ResolvePendingSwitch(Scene& scene, eg::render::IRenderer& renderer,
                              std::uintptr_t ownerWindow);
    void DrawUnsavedChangesPrompt();
    bool IsSceneDirty(const Scene& scene) const;
    bool SaveCurrentSceneAndProject(Scene& scene);
    void EnsureProjectRelativeReferences(Scene& scene);
    void NoteSceneSaved(const Scene& scene);
    void RequestSwitch(PendingProjectSwitch&& pending, const Scene& scene);
    void FinalizeSwitch(PendingProjectSwitch&& pending, Scene& scene,
                        eg::render::IRenderer& renderer, std::uintptr_t ownerWindow);
    void ApplyProjectSwitch(eg::Project&& project, Scene&& loadedScene,
                            const std::string& sceneRelative, std::uint64_t sceneVersion,
                            Scene& scene, eg::render::IRenderer& renderer,
                            std::uintptr_t ownerWindow,
                            const std::optional<eg::EditorSettings>& editorSettings);
    void StageOpenProject(const std::filesystem::path& manifestPath, const Scene& scene);
    void StageOpenLooseSceneFile(const std::filesystem::path& scenePath, const Scene& scene);
    void ApplyLooseSceneOpen(Scene&& loadedScene, const std::filesystem::path& scenePath,
                             Scene& scene, eg::render::IRenderer& renderer,
                             const std::uintptr_t ownerWindow);
    void StageProjectOpen(eg::Project&& project, const Scene& scene);
    void StageConvertLooseScene(const std::filesystem::path& folder, const Scene& scene);
    eg::EditorSettings CaptureEditorSettings() const;
    void ApplyEditorSettings(const eg::EditorSettings& settings);
    void WriteCurrentProjectSettings() const;
    void StageProjectSceneSwitch(const std::filesystem::path& sceneAbsolute,
                                 const std::string& sceneRelative, const Scene& scene);
    void PerformSaveAs(const std::filesystem::path& folder, Scene& scene,
                       eg::render::IRenderer& renderer, std::uintptr_t ownerWindow);
    void DetachProject();
    void UpdateWindowTitle(std::uintptr_t ownerWindow, bool dirty);
    void EnsureRecentProjectsLoaded();
    void RecordRecentProject(const std::filesystem::path& manifestPath);
    std::filesystem::path CurrentSceneDirectory() const;
    std::filesystem::path AssetBaseDirectory() const;
    void ApplyMaterialDialogResults(Scene& scene);
    void ApplyImportMaterialResults();
    void ApplyModelImport(Scene& scene);
    void EnsureModelsUploaded(const Scene& scene, eg::render::IRenderer& renderer);
    std::filesystem::path ResolveModelPath(const SceneObject& object) const;
    ModelBoundsProvider MakeBoundsProvider() const
    {
        return [this](const SceneObject& object, Vec3& boundsMin, Vec3& boundsMax) {
            return m_modelCache.BoundsFor(object, boundsMin, boundsMax);
        };
    }

    std::uint64_t m_selectedObjectId = 0;
    enum class GizmoMode { Hand, Translate, Rotate, Scale, Universal };
    EditorCamera m_camera;
    bool m_localSpace = false;
    bool m_useCenterPivot = true;
    bool m_snapEnabled = false;
    GizmoSettings m_gizmoSettings{};
    EditorHistory m_history;
    std::vector<std::uint64_t> m_selectedObjectIds;
    std::vector<TransformState> m_gizmoBefore;
    SceneObject m_propertyEditBefore;
    std::uint64_t m_propertyEditObjectId = 0;
    bool m_propertyEditActive = false;
    char m_scenePath[260] = "scene.egscene";
    std::string m_status;
    std::deque<std::string> m_consoleMessages;
    std::deque<FileDialogPurpose> m_pendingFileDialogs;
    std::deque<FileDialogResult> m_fileDialogResults;
    std::uint64_t m_pendingMaterialObjectId = 0;
    int m_pendingMaterialSlot = -1; // -1: primitive material; >= 0: model slot
    // Inspector texture thumbnails, held for the editor's lifetime (keyed by
    // resolved path + color space; InvalidTextureHandle marks load failure).
    std::unordered_map<std::string, eg::render::TextureHandle> m_textureThumbnails;
    ModelCache m_modelCache;
    std::unordered_set<std::string> m_reportedMissingModels;
    ModelImportDialog m_importDialog;
    int m_pendingImportMaterialSlot = -1;
    bool m_showViewportGrid = true;
    bool m_showViewportStats = true;
    RuntimeSession m_runtimeSession;
    FrameTimeProfiler m_frameTimeProfiler;
    RecentScenes m_recentScenes;
    bool m_recentScenesLoaded = false;
    // Project mode (Phase 3). Inactive until a project is opened or created;
    // loose-file behaviour is unchanged while m_hasProject is false.
    eg::Project m_project{};
    bool m_hasProject = false;
    std::string m_currentSceneRelative;
    std::filesystem::path m_currentSceneAbsolutePath;
    std::uint64_t m_openSceneVersion = 9;
    Scene m_savedScene{};
    bool m_hasSavedScene = false;
    std::optional<FileDialogResult> m_projectDialogResult;
    std::optional<PendingProjectSwitch> m_pendingSwitch;
    SwitchDecision m_switchDecision = SwitchDecision::Pending;
    bool m_unsavedPromptRequested = false;
    bool m_unsavedPromptShown = false;
    bool m_saveDialogForSwitch = false;
    std::uintptr_t m_ownerWindow = 0;
    RecentProjects m_recentProjects;
    bool m_recentProjectsLoaded = false;
    bool m_frameDirty = false;
    std::string m_lastWindowTitle;
    std::filesystem::path m_looseSceneAbsolutePath;
    std::string m_projectIniPath;
    const std::string m_looseIniPath = "imgui.ini";
    bool m_boxSelecting = false;
    bool m_boxSelectionAdditive = false;
    float m_selectionStartX = 0.0F;
    float m_selectionStartY = 0.0F;
    bool m_gizmoWasUsing = false;
    float m_rawMouseDeltaX = 0.0F;
    float m_rawMouseDeltaY = 0.0F;
    float m_objectsPanelWidth = 230.0F;
    float m_propertiesPanelWidth = 300.0F;
    float m_consolePanelHeight = 80.0F;
    GizmoMode m_gizmoMode = GizmoMode::Translate;
    // Add Light popup state. New-light edits happen on temporary copies
    // until Apply; the scene is mutated only by Apply/Delete actions.
    enum class PendingLightKind { None, Hemisphere, Directional };
    bool m_addLightPopupOpen = false;
    bool m_addLightPopupRequested = false;
    bool m_chooseLightOpen = false;
    PendingLightKind m_pendingLightKind = PendingLightKind::None;
    HemisphereLight m_newHemisphereLight{};
    DirectionalLight m_newDirectionalLight{};
    std::unordered_map<std::uint64_t, HemisphereLight> m_editHemisphereLights;
    std::unordered_map<std::uint64_t, DirectionalLight> m_editDirectionalLights;
};

} // namespace eg::editor
