#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>

#include <cstdint>

namespace eg::editor {

class EditorPanels {
public:
    void Draw(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }

private:
    void DrawObjectList(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    void DrawProperties(Scene& scene);

    std::uint64_t m_selectedObjectId = 0;
    enum class GizmoMode { Translate, Rotate, Scale };
    float m_cameraYaw = 0.0F;
    float m_cameraPitch = -0.22F;
    Vec3 m_cameraPosition{0.0F, 1.5F, 6.0F};
    bool m_cameraLooking = false;
    GizmoMode m_gizmoMode = GizmoMode::Translate;
};

} // namespace eg::editor
