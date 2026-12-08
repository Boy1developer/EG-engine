#pragma once

#include <eg/engine/PhysicsWorld.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace eg::editor {

struct GizmoSettings {
    float screenSize = 0.12F;
    float moveSnap = 0.5F;
    float rotateSnapDegrees = 15.0F;
    float scaleSnap = 0.1F;
};

enum class UnsavedChoice { Save, Discard, Cancel };

// Platform dialogs, supplied by the host application.
struct FileDialogs {
    std::function<std::optional<std::filesystem::path>()> chooseOpen;
    std::function<std::optional<std::filesystem::path>()> chooseSave;
    std::function<UnsavedChoice()> confirmUnsaved;
};

class EditorPanels {
public:
    void Draw(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }
    void AddRawMouseDelta(float deltaX, float deltaY);
    bool IsCameraCapturingMouse() const { return m_camera.IsFlying(); }

    // Replaces the scene with the starter content (ground, cube, capsule).
    void NewDefaultScene(Scene& scene);
    void SetFileDialogs(FileDialogs dialogs) { m_dialogs = std::move(dialogs); }
    // Runs a New/Open/Save request. Call between frames: dialogs block.
    void ProcessFileActions(Scene& scene);
    // True when it is safe to throw the current scene away (saved, discarded, or unchanged).
    bool ConfirmDiscard(Scene& scene);
    // While playing, the edited scene is the snapshot taken when Play started.
    bool HasUnsavedChanges(const Scene& scene) const {
        return (IsPlaying() ? m_playSnapshot : scene.Objects()) != m_savedObjects;
    }
    bool IsPlaying() const { return m_physics != nullptr; }
    bool IsPaused() const { return m_paused; }
    void Play(const Scene& scene);
    void TogglePause();
    // Ends play mode and restores the scene to how it was before Play.
    void Stop(Scene& scene);
    const std::filesystem::path& ScenePath() const { return m_scenePath; }

private:
    enum class GizmoMode { Hand, Translate, Rotate, Scale, Universal };
    enum class FileAction { None, New, Open, Save, SaveAs };

    void DrawMenuBar(Scene& scene);
    void DrawToolbar(Scene& scene);
    void DrawStatusBar(const Scene& scene);
    void DrawDockSpace();
    void HandleShortcuts(Scene& scene);
    void DrawHierarchy(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    void DrawInspector(Scene& scene);
    void DrawEventSheet();
    void DrawConsole();
    void Log(std::string message);

    bool IsSelected(std::uint64_t id) const;
    void SelectOnly(std::uint64_t id);
    void ToggleSelection(std::uint64_t id);
    void ClearSelection();
    void PruneSelection(const Scene& scene);

    void AddObject(Scene& scene, ObjectType type);
    void DuplicateSelection(Scene& scene);
    void DeleteSelection(Scene& scene);
    void Undo(Scene& scene);
    void Redo(Scene& scene);
    bool Save(Scene& scene, bool chooseNewPath);
    void ResetDocument(const Scene& scene);

    // Invariant: m_selectedObjectId (the primary) is 0 only when the list is empty,
    // and is otherwise one of m_selectedObjectIds.
    std::uint64_t m_selectedObjectId = 0;
    std::vector<std::uint64_t> m_selectedObjectIds;

    EditorCamera m_camera;
    bool m_localSpace = false;
    bool m_useCenterPivot = true;
    bool m_snapEnabled = false;
    GizmoSettings m_gizmoSettings{};
    GizmoMode m_gizmoMode = GizmoMode::Translate;
    std::vector<TransformState> m_gizmoBefore;
    bool m_gizmoWasUsing = false;

    std::unique_ptr<PhysicsWorld> m_physics;
    std::vector<SceneObject> m_playSnapshot;
    bool m_paused = false;

    EditorHistory m_history;
    bool m_historyReady = false;

    FileDialogs m_dialogs;
    FileAction m_pendingFileAction = FileAction::None;
    std::filesystem::path m_scenePath;
    std::vector<SceneObject> m_savedObjects;
    std::vector<std::string> m_log;
    char m_filter[64]{};
    bool m_resetLayout = false;
    int m_focusSceneFrames = 0;

    bool m_boxPending = false;
    float m_boxStartX = 0.0F;
    float m_boxStartY = 0.0F;
    float m_rawMouseDeltaX = 0.0F;
    float m_rawMouseDeltaY = 0.0F;
};

} // namespace eg::editor
