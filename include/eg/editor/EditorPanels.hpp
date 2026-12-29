#pragma once

#include <eg/engine/DirtyCheckPolicy.hpp>
#include <eg/engine/EditorSettings.hpp>
#include <eg/engine/EventRuntime.hpp>
#include <eg/engine/Interpolation.hpp>
#include <eg/engine/Project.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/SceneRuntime.hpp>
#include <eg/engine/RuntimeSession.hpp>
#include <imgui.h>

#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/EventSheetPanel.hpp>
#include <eg/editor/FrameTimeProfiler.hpp>
#include <eg/editor/ModelCache.hpp>
#include <eg/editor/ModelImportDialog.hpp>
#include <eg/editor/RecentProjects.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/engine/CursorLockPolicy.hpp>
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
    OpenProjectFile,
    SaveProjectFile, // First save: choose the .egproj the project lives at.
    SaveAsFolder,
    EventTexturePath, // An event picker texture field asked for an image.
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
    // Stages a Quit switch (ignored while another switch is pending) so the
    // unsaved-changes prompt decides whether the window may close.
    void RequestClose(const Scene& scene);
    bool CloseApproved() const;
    // Best-effort emergency recovery write used by the hosts' crash handlers.
    void EmergencySave(const Scene& scene) noexcept;
    // Suppresses the startup restore prompt (CI smoke runs).
    void SetSuppressRestorePrompt(const bool suppress) { m_suppressRestorePrompt = suppress; }
    std::optional<FileDialogResult> TakeFileDialogResult();
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }
    void AddRawMouseDelta(float deltaX, float deltaY);
    // Per-frame Win32 counters from the host (raw input and cursor calls);
    // shown in the viewport stats overlay and expected to stay 0 when idle.
    void SetMouseDebugCounters(std::uint64_t rawEvents, std::uint64_t rawBatches,
                               std::uint64_t cursorCalls);
    // Cursor mode the OS should apply this frame (from CursorLockPolicy).
    eg::CursorMode WantedCursorMode() const { return m_cursorLockDecision.effective; }
    // Title the host should apply to its own window (the Win32 path sets it
    // inside the panels; other hosts read it and set their window title).
    const std::string& WindowTitle() const { return m_lastWindowTitle; }
    // True while a native file dialog is queued (the host releases the cursor
    // before opening one).
    bool HasPendingFileDialog() const { return !m_pendingFileDialogs.empty(); }

private:
    void DrawSceneToolbar(Scene& scene, eg::render::IRenderer& renderer);
    // Play-mode helpers over the scene stack: the active scene's runtime,
    // its prewarm/dropped-row notes, and the provider that loads scenes
    // for switch actions from the project.
    eg::EventRuntime* PlayRuntime() { return m_sceneRuntime.ActiveRuntime(); }
    const eg::EventRuntime* PlayRuntime() const { return m_sceneRuntime.ActiveRuntime(); }
    bool PlayUsesMouse() const
    {
        const eg::EventRuntime* runtime = PlayRuntime();
        return runtime != nullptr && runtime->Sheet().usesMouse();
    }
    void NotePlaySceneStarted(eg::render::IRenderer& renderer);
    // This frame's world ray through the mouse (center when locked), using
    // the current viewport size; called before the Play tick and again
    // after the viewport is drawn so picking never uses a stale ray.
    void ComputePlayRay(SceneViewportRenderer& viewport, const ImVec2& viewportMin,
                        const ImVec2& viewportSize);
    static bool LoadPlayScene(void* context, const std::string& name, Scene& outScene);
    static void PlaySceneSwitch(void* context, SceneRuntime& runtime);
    void DrawObjectList(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                      eg::render::IRenderer& renderer);
    void DrawEventSheet(Scene& scene);
    // Switches the center panel between the 3D view and the event sheet.
    // Viewport interaction state is dropped when leaving the 3D view; the
    // camera, selection and gizmo mode themselves are kept.
    enum class CenterView { Scene, Events };
    void SwitchCenterView(CenterView view);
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
        enum class Kind { OpenProject, NewProject, SwitchScene, NewSceneInProject, Quit };
        Kind kind = Kind::OpenProject;
        eg::Project project{};
        Scene scene{};
        std::size_t sceneIndex = 0;
        std::filesystem::path manifestPath;
        std::optional<eg::EditorSettings> editorSettings;
    };
    enum class SwitchDecision { Pending, Save, Discard, Cancel };

    void ProcessProjectDialogResults(Scene& scene, eg::render::IRenderer& renderer,
                                     std::uintptr_t ownerWindow);
    void ResolvePendingSwitch(Scene& scene, eg::render::IRenderer& renderer,
                              std::uintptr_t ownerWindow);
    void DrawUnsavedChangesPrompt();
    void DrawRestorePrompt(Scene& scene);
    void RestoreRecovery(Scene& scene);
    void CheckForRecovery();
    std::filesystem::path CurrentRecoveryPath() const;
    bool IsSceneDirty(const Scene& scene);
    bool SaveCurrentSceneAndProject(Scene& scene);
    void NoteSceneSaved(const Scene& scene);
    void RequestSwitch(PendingProjectSwitch&& pending, const Scene& scene);
    void FinalizeSwitch(PendingProjectSwitch&& pending, Scene& scene,
                        eg::render::IRenderer& renderer, std::uintptr_t ownerWindow);
    void ApplyProjectSwitch(eg::Project project, Scene&& loadedScene,
                            std::size_t sceneIndex, Scene& scene,
                            eg::render::IRenderer& renderer, std::uintptr_t ownerWindow,
                            const std::optional<eg::EditorSettings>& editorSettings);
    void ResetSceneState(Scene&& loadedScene, Scene& scene,
                         eg::render::IRenderer& renderer);
    void StageOpenProject(const std::filesystem::path& manifestPath, const Scene& scene);
    void StageProjectOpen(eg::Project&& project, const Scene& scene);
    void StageProjectSceneSwitch(std::size_t sceneIndex, const Scene& scene);
    void FirstSaveToProjectFile(const std::filesystem::path& manifestPath, Scene& scene,
                                eg::render::IRenderer& renderer, std::uintptr_t ownerWindow);
    void SaveProjectStructure();
    void DrawSceneSwitcher(Scene& scene);
    void DrawSceneRenamePopup(Scene& scene);
    std::string CurrentSceneName() const;
    std::string NextSceneName() const;
    void SetProjectIniPath();
    eg::EditorSettings CaptureEditorSettings() const;
    void ApplyEditorSettings(const eg::EditorSettings& settings);
    void WriteCurrentProjectSettings() const;
    void PerformSaveAs(const std::filesystem::path& folder, Scene& scene,
                       eg::render::IRenderer& renderer, std::uintptr_t ownerWindow);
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
    // The clock lives in m_runtimeSession; the scenes and their event
    // runtimes live in the stack (switch actions push/pop/replace entries).
    SceneRuntime m_sceneRuntime;
    // Pre-tick transforms for rendering between fixed ticks during Play.
    eg::TransformInterpolator m_interpolator;
    // Copy of the untitled scene at Play start, so a switch back to it (its
    // name is empty without a project) can reload it from the provider.
    std::optional<Scene> m_untitledPlayScene;
    // Set by the switch sink when a tick changed the active scene; the next
    // Draw prewarms the new top scene's materials.
    bool m_playSceneSwitched = false;
    InputLatch m_inputLatch;
    // Play Input Capture: the viewport mouse goes to the events (Alt gives it
    // back to the editor temporarily). Persisted in EditorSettings.
    bool m_playMouseToEvents = true;
    // Buttons whose press started inside the viewport; only those reach the
    // events (a press outside and dragged in must not count).
    std::uint8_t m_playMouseHeld = 0;
    bool m_appFocused = true; // last frame's focus, for the resume edge
    // Last viewport rectangle, hover state and world ray drawn (the input
    // sampling above the viewport reads them one frame behind).
    float m_playViewportX = 0.0F;
    float m_playViewportY = 0.0F;
    float m_playViewportWidth = 0.0F;
    float m_playViewportHeight = 0.0F;
    bool m_playViewportHovered = false;
    bool m_playViewGizmoHovered = false;
    bool m_playRayValid = false;
    float m_playRayOrigin[3]{};
    float m_playRayDirection[3]{};
    // Whether this frame's ray was already computed from the current size.
    bool m_playRayComputedThisFrame = false;
    // An image picked for the event picker's texture field, waiting for the
    // next Events draw to be handed over.
    std::optional<std::string> m_pendingEventTexturePath;
    // This frame's cursor decision; effective doubles as the previous one
    // for the next frame (discardNextDelta on a change).
    eg::CursorLockDecision m_cursorLockDecision;
    // Per-frame Win32 counters from the host.
    std::uint64_t m_debugRawEvents = 0;
    std::uint64_t m_debugRawBatches = 0;
    std::uint64_t m_debugCursorCalls = 0;
    EventSheetPanel m_eventSheetPanel;
    FrameTimeProfiler m_frameTimeProfiler;
    // Project state. A project is inactive until one is opened or the first
    // save writes one; the scenes (and their documents) live in m_project.
    eg::Project m_project{};
    // Cached project scene names for the picker dropdowns; rebuilt only
    // when the names themselves change.
    std::vector<std::string> m_projectSceneNames;
    bool m_hasProject = false;
    std::size_t m_currentSceneIndex = 0;
    Scene m_savedScene{};
    std::string m_savedSceneText;
    bool m_dirtyCacheValid = false;
    bool m_dirtyCacheResult = false;
    std::uint64_t m_dirtyCacheStructureRevision = 0;
    std::uint64_t m_dirtyCacheHistoryGeneration = 0;
    DirtyCheckPolicy m_dirtyCheckPolicy;
    std::vector<bool> m_prevKeysDown;
    bool m_itemWasActive = false;
    bool m_hasSavedScene = true; // Baseline: the empty startup scene.
    std::optional<FileDialogResult> m_projectDialogResult;
    std::optional<PendingProjectSwitch> m_pendingSwitch;
    SwitchDecision m_switchDecision = SwitchDecision::Pending;
    bool m_closeApproved = false;
    bool m_unsavedPromptRequested = false;
    bool m_unsavedPromptShown = false;
    bool m_saveDialogForSwitch = false;
    std::uintptr_t m_ownerWindow = 0;
    RecentProjects m_recentProjects;
    bool m_recentProjectsLoaded = false;
    bool m_frameDirty = false;
    float m_autosaveTimer = 0.0F;
    bool m_restorePromptPending = false;
    bool m_restorePromptRequested = false;
    bool m_restorePromptShown = false;
    bool m_startupRecoveryChecked = false;
    bool m_suppressRestorePrompt = false;
    std::string m_lastWindowTitle;
    std::string m_projectIniPath;
    const std::string m_defaultIniPath = "imgui.ini";
    // Scene bar: rename popup state.
    bool m_renameSceneRequested = false;
    std::size_t m_renameSceneIndex = 0;
    std::string m_renameSceneBuffer;
    bool m_boxSelecting = false;
    bool m_boxSelectionAdditive = false;
    CenterView m_centerView = CenterView::Scene;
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
