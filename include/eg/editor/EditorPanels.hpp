#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/engine/RuntimeSession.hpp>
#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/FrameTimeProfiler.hpp>
#include <eg/editor/RecentScenes.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace eg::editor {

struct GizmoSettings {
    float screenSize = 0.12F;
    float moveSnap = 0.5F;
    float rotateSnapDegrees = 15.0F;
    float scaleSnap = 0.1F;
};

class EditorPanels {
public:
    void Draw(Scene& scene, SceneViewportRenderer& viewport, eg::render::IRenderer& renderer);
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }
    void AddRawMouseDelta(float deltaX, float deltaY);
    bool IsCameraCapturingMouse() const { return m_camera.IsFlying(); }

private:
    void DrawSceneToolbar(Scene& scene);
    void DrawObjectList(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                      eg::render::IRenderer& renderer);
    void DrawProperties(Scene& scene);
    void SetStatus(std::string message);
    void DrawConsole(float height);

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
    bool m_showViewportGrid = true;
    bool m_showViewportStats = true;
    RuntimeSession m_runtimeSession;
    FrameTimeProfiler m_frameTimeProfiler;
    RecentScenes m_recentScenes;
    bool m_recentScenesLoaded = false;
    bool m_boxSelecting = false;
    bool m_boxSelectionAdditive = false;
    float m_selectionStartX = 0.0F;
    float m_selectionStartY = 0.0F;
    bool m_gizmoWasUsing = false;
    float m_rawMouseDeltaX = 0.0F;
    float m_rawMouseDeltaY = 0.0F;
    float m_objectsPanelWidth = 230.0F;
    float m_propertiesPanelWidth = 300.0F;
    float m_consolePanelHeight = 120.0F;
    GizmoMode m_gizmoMode = GizmoMode::Translate;
};

} // namespace eg::editor
